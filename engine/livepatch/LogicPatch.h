#pragma once
// LivePatch Stage 33 — live data and graph logic reload (Kind::Logic). The target is a live data owner registered
// with the running Simulation (engine/sim/LiveData.h): "rules" (GameCore rules tuning, engine/game/LiveRules.h),
// "native:<id>" (native module configuration) and any later owner (AI graphs, mechanics configs). The payload is
// the owner's own format. Same pattern as Stage 31: at the paused barrier take an authoritative snapshot, fold and
// install the payload now as recorded player-0 commands at the current tick, compare the expected checksum in the
// paused refresh, roll back exactly by restoring the snapshot; network/hosted sessions refuse.
//
// Presentation-only data (InputFlow bindings, UI documents) is not simulation state: it uses Kind Ui /
// PresentationSettings through its own owners, not this adapter. Gameplay Lua is never a Logic payload.
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include "engine/sim/Simulation.h"
#include <functional>
#include <optional>
#include <string>

namespace aiverse::livepatch {

struct LogicPatchHost {
    Simulation* sim = nullptr;
    std::function<bool()> editable;   // local, not playback, not hosted; paused at the owner barrier
    // Optional: authoritative checksum the paused refresh must now see at this tick (post-reload after publication,
    // pre-reload after rollback), and the target whose data changed (the client refreshes its display copies).
    std::function<void(uint64_t tick, uint64_t checksum, const std::string& target)> changed;
    // Optional: called before staging a target (Stage 35: the host offers newly built code:<id> versions).
    std::function<void(const std::string& target)> beforePrepare{};
};

class PreparedLogicPatch final : public PreparedPatch {
public:
    PreparedLogicPatch(LogicPatchHost host, uint64_t tick, std::string target, std::string payload)
        : host_(std::move(host)), tick_(tick), target_(std::move(target)), payload_(std::move(payload)) {}
    Mutation publish() noexcept override {
        try {
            Simulation& sim = *host_.sim;
            if (published_ || !allowed()) return Mutation::Unchanged;
            sim.saveState(before_);
            beforeChecksum_ = sim.checksum();
            const auto r = sim.applyLiveData(target_, payload_, &lastError_);
            if (r != LiveEditResult::Ok) {
                lastRefusal_ = r;
                sim.loadState(before_);
                return sim.checksum() == beforeChecksum_ ? Mutation::Unchanged : Mutation::Indeterminate;
            }
            afterChecksum_ = sim.checksum();
            afterExecuted_ = sim.executedCommands().size();
            published_ = true;
            if (host_.changed) host_.changed(sim.tick(), afterChecksum_, target_);
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    Mutation rollback() noexcept override {
        try {
            Simulation& sim = *host_.sim;
            if (!published_ || !allowed() || sim.executedCommands().size() != afterExecuted_ ||
                sim.checksum() != afterChecksum_)
                return Mutation::Unchanged;
            sim.loadState(before_);   // also reinstalls the owner's previous state (SimSnapshot::liveData)
            if (sim.checksum() != beforeChecksum_) return Mutation::Indeterminate;
            published_ = false;
            if (host_.changed) host_.changed(sim.tick(), beforeChecksum_, target_);
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    std::optional<uint64_t> expectedChecksum() const { return published_ ? std::optional(afterChecksum_) : std::nullopt; }
    uint64_t beforeChecksum() const { return beforeChecksum_; }
    const std::string& target() const { return target_; }
    LiveEditResult lastRefusal() const { return lastRefusal_; }
    const std::string& lastError() const { return lastError_; }

private:
    bool allowed() const {
        return host_.sim && host_.editable && host_.editable() && host_.sim->liveEditsAllowed() &&
               host_.sim->tick() == tick_;
    }
    LogicPatchHost host_;
    uint64_t tick_ = 0;
    std::string target_, payload_;
    SimSnapshot before_;
    uint64_t beforeChecksum_ = 0, afterChecksum_ = 0;
    std::size_t afterExecuted_ = 0;
    LiveEditResult lastRefusal_ = LiveEditResult::Ok;
    std::string lastError_;
    bool published_ = false;
};

class LogicPatchAdapter final : public Adapter {
public:
    explicit LogicPatchAdapter(LogicPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        return k == Kind::Logic && host_.sim && host_.sim->liveDataOwner(target) != nullptr;
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const uint8_t> payload) override {
        lastError_.clear();
        if (!host_.sim || !host_.editable || !host_.editable() || !host_.sim->liveEditsAllowed() ||
            e.tick != host_.sim->tick() || !supports(e.kind, e.target))
            return nullptr;
        if (host_.sim->hasCommandSink() && e.target.starts_with("code:")) {   // a network match (Stage 50)
            lastError_ = "a code: module is loaded on this machine only; in a network match use lua:<id> or native:<id>";
            return nullptr;
        }
        if (host_.beforePrepare) host_.beforePrepare(e.target);
        const std::string bytes(reinterpret_cast<const char*>(payload.data()), payload.size());
        if (!host_.sim->checkLiveData(e.target, bytes, &lastError_)) return nullptr;   // pure: no mutation
        auto p = std::make_unique<PreparedLogicPatch>(host_, e.tick, e.target, bytes);
        last_ = p.get();
        return p;
    }
    PreparedLogicPatch* last() const { return last_; }
    const std::string& lastError() const { return lastError_; }
    void forget() { last_ = nullptr; }

private:
    LogicPatchHost host_;
    PreparedLogicPatch* last_ = nullptr;
    std::string lastError_;
};

// Read model for MARKUP/MCP: the reloadable live data targets of the running simulation.
inline Json logicPatchTargets(const Simulation& sim) {
    Json rows = Json::array();
    for (const auto& o : sim.liveDataOwners()) {
        Json row = Json::object();
        row.set("target", Json::string(o.target));
        row.set("title", Json::string(o.title));
        row.set("maxBytes", Json::number(int64_t(o.maxBytes)));
        row.set("changed", Json::fromBool(sim.liveDataChanged(o.target)));
        rows.push(std::move(row));
    }
    Json out = Json::object();
    out.set("targets", std::move(rows));
    return out;
}

} // namespace aiverse::livepatch
