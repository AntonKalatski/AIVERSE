#pragma once
// LivePatch Stage 31 — object edits (Kind::Object). Owner decision (2026-12-05, option A): at the paused
// barrier take an authoritative snapshot, apply the edit immediately as a player-0 system command recorded at
// the current tick (engine/sim/LiveEdit.h), so saves and replays stay valid; the paused-refresh check compares
// against the expected post-edit state; rollback restores the snapshot exactly. Network and ambient hosted
// sessions refuse. A native Studio host may supply the explicit local-owner lease documented in Stage 31's
// 12H-B2-B extension; the same editable barrier and command-sink refusal still apply.
//
// Targets: entity:INDEX:GENERATION (set/remove ops on that entity) and world (spawn ops).
// Payload: UTF-8 JSON, at most 16 KiB:
//   {"ops":[{"op":"set","component":"Transform","field":"pos","value":[x,y,z]},
//           {"op":"remove"},
//           {"op":"spawn","type":"<rules type id>","owner":0,"point":[x,y,z]}]}
// At most 16 ops, applied in order, all or nothing. Numbers are plain decimals (Fixed, no floating point).
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include "engine/sim/Simulation.h"
#include <charconv>
#include <functional>
#include <optional>
#include <vector>

namespace aiverse::livepatch {

inline constexpr std::size_t kObjectPatchMaxBytes = 16u * 1024u;
inline constexpr std::size_t kObjectPatchMaxOps = 16;

inline std::optional<Entity> parseEntityAddress(std::string_view s) noexcept {
    if (!s.starts_with("entity:")) return {};
    s.remove_prefix(7);
    const auto colon = s.find(':');
    if (colon == std::string_view::npos) return {};
    auto number = [](std::string_view t, uint32_t& out) {
        if (t.empty() || t.size() > 10 || (t.size() > 1 && t.front() == '0')) return false;
        const auto r = std::from_chars(t.data(), t.data() + t.size(), out);
        return r.ec == std::errc{} && r.ptr == t.data() + t.size();
    };
    Entity e;
    if (!number(s.substr(0, colon), e.index) || !number(s.substr(colon + 1), e.gen) || !e.valid()) return {};
    return e;
}
inline std::string entityAddress(Entity e) {
    return "entity:" + std::to_string(e.index) + ":" + std::to_string(e.gen);
}

// Converts the JSON payload into typed edits against the simulation's registered writers. No mutation.
inline std::optional<std::vector<LiveEdit>> parseObjectPatch(const Simulation& sim, std::string_view target,
                                                             std::span<const uint8_t> bytes,
                                                             std::string* why = nullptr) {
    auto fail = [&](const char* reason) -> std::optional<std::vector<LiveEdit>> {
        if (why) *why = reason;
        return std::nullopt;
    };
    if (bytes.empty() || bytes.size() > kObjectPatchMaxBytes) return fail("payload size");
    const bool world = target == "world";
    const auto entity = world ? std::optional<Entity>{} : parseEntityAddress(target);
    if (!world && !entity) return fail("target");
    if (entity && !sim.world().alive(*entity)) return fail("stale entity");
    try {
        const auto j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (!j.isObject() || j.size() != 1 || !j["ops"].isArray()) return fail("payload shape");
        const auto& ops = j["ops"];
        if (ops.size() == 0 || ops.size() > kObjectPatchMaxOps) return fail("op count");
        auto fixedArray = [](const Json& a, std::size_t n, std::vector<int64_t>& out) {
            if (n == 1) {
                if (!a.isNumber()) return false;
                out.push_back(a.fx().raw);
                return true;
            }
            if (!a.isArray() || a.size() != n) return false;
            for (std::size_t i = 0; i < n; ++i) {
                if (!a[i].isNumber()) return false;
                out.push_back(a[i].fx().raw);
            }
            return true;
        };
        std::vector<LiveEdit> edits;
        bool removed = false;
        for (const auto& op : ops.items()) {
            if (!op.isObject() || removed) return fail(removed ? "op after remove" : "op shape");
            const std::string kind = op.getStr("op");
            LiveEdit e;
            if (kind == "set") {
                if (!entity || op.size() != 4) return fail("set needs an entity target and component, field, value");
                e.op = LiveEditOp::SetField;
                e.entity = *entity;
                e.component = op.getStr("component");
                e.field = op.getStr("field");
                const auto* f = sim.liveEditField(e.component, e.field);
                if (!f) return fail("unknown field");
                if (f->kind == LiveEditValue::Integer) {
                    const auto& v = op["value"];
                    if (!v.isNumber() || v.fx().raw % Fixed::kOne != 0) return fail("integer value");
                    e.value.push_back(v.fx().toInt());
                } else if (!fixedArray(op["value"], liveEditArity(f->kind), e.value)) {
                    return fail("value");
                }
            } else if (kind == "remove") {
                if (!entity || op.size() != 1 || !sim.liveEditCanRemove()) return fail("remove");
                e.op = LiveEditOp::Remove;
                e.entity = *entity;
                removed = true;
            } else if (kind == "spawn") {
                if (!world || op.size() != 4 || !sim.liveEditCanSpawn()) return fail("spawn needs the world target");
                e.op = LiveEditOp::Spawn;
                e.component = op.getStr("type");
                const auto& owner = op["owner"];
                if (!owner.isNumber() || owner.fx().raw % Fixed::kOne != 0 || owner.fx().raw < 0 ||
                    owner.fx().toInt() > int64_t(sim.players().size()))
                    return fail("owner");
                e.value.push_back(owner.fx().toInt());
                std::vector<int64_t> p;
                if (!fixedArray(op["point"], 3, p)) return fail("point");
                e.point = {Fixed::fromRaw(p[0]), Fixed::fromRaw(p[1]), Fixed::fromRaw(p[2])};
            } else {
                return fail("unknown op");
            }
            if (encodeLiveEdit(e).type != kLiveEditCommand) return fail("names");
            edits.push_back(std::move(e));
        }
        return edits;
    } catch (...) {
        return fail("json");
    }
}

// Host conditions checked at every publication/rollback. All must hold: local authority (no network sink is
// also checked by the simulation), not a replay playback, the same simulation that was prepared against.
struct ObjectPatchHost {
    Simulation* sim = nullptr;
    std::function<bool()> editable;   // local, not playback; standalone or explicit Studio owner lease; paused barrier
    // Optional: authoritative checksum the paused-refresh check must now see at this tick (post-edit after
    // publication, pre-edit after rollback); also the cue to re-extract the presented scene.
    std::function<void(uint64_t tick, uint64_t checksum)> changed{};
};

class PreparedObjectPatch final : public PreparedPatch {
public:
    PreparedObjectPatch(ObjectPatchHost host, uint64_t tick, std::vector<LiveEdit> edits)
        : host_(std::move(host)), tick_(tick), edits_(std::move(edits)) {}
    Mutation publish() noexcept override {
        try {
            Simulation& sim = *host_.sim;
            if (published_ || !allowed()) return Mutation::Unchanged;
            sim.saveState(before_);
            beforeChecksum_ = sim.checksum();
            spawned_.clear();
            for (const auto& e : edits_) {
                Entity made;
                const auto r = sim.applyLiveEdit(e, &made);
                if (r != LiveEditResult::Ok) {
                    lastRefusal_ = r;
                    sim.loadState(before_);
                    return sim.checksum() == beforeChecksum_ ? Mutation::Unchanged : Mutation::Indeterminate;
                }
                if (made.valid()) spawned_.push_back(made);
            }
            afterChecksum_ = sim.checksum();
            afterExecuted_ = sim.executedCommands().size();
            published_ = true;
            if (host_.changed) host_.changed(sim.tick(), afterChecksum_);
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    Mutation rollback() noexcept override {
        try {
            Simulation& sim = *host_.sim;
            // Exact restoration only from the same paused tick with nothing executed or changed since publication.
            if (!published_ || !allowed() || sim.executedCommands().size() != afterExecuted_ ||
                sim.checksum() != afterChecksum_)
                return Mutation::Unchanged;
            sim.loadState(before_);
            if (sim.checksum() != beforeChecksum_) return Mutation::Indeterminate;
            published_ = false;
            if (host_.changed) host_.changed(sim.tick(), beforeChecksum_);
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    // The paused-refresh authority check compares against this after preview (not the pre-edit state).
    std::optional<uint64_t> expectedChecksum() const { return published_ ? std::optional(afterChecksum_) : std::nullopt; }
    uint64_t beforeChecksum() const { return beforeChecksum_; }
    const std::vector<Entity>& spawned() const { return spawned_; }
    const std::vector<LiveEdit>& edits() const { return edits_; }
    LiveEditResult lastRefusal() const { return lastRefusal_; }

private:
    bool allowed() const {
        return host_.sim && host_.editable && host_.editable() && !host_.sim->hasCommandSink() &&
               host_.sim->tick() == tick_;
    }
    ObjectPatchHost host_;
    uint64_t tick_ = 0;
    std::vector<LiveEdit> edits_;
    SimSnapshot before_;
    uint64_t beforeChecksum_ = 0, afterChecksum_ = 0;
    std::size_t afterExecuted_ = 0;
    std::vector<Entity> spawned_;
    LiveEditResult lastRefusal_ = LiveEditResult::Ok;
    bool published_ = false;
};

class ObjectPatchAdapter final : public Adapter {
public:
    explicit ObjectPatchAdapter(ObjectPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        return k == Kind::Object && (target == "world" || parseEntityAddress(target).has_value());
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const uint8_t> payload) override {
        if (!host_.sim || !host_.editable || !host_.editable() || host_.sim->hasCommandSink() ||
            e.tick != host_.sim->tick() || !supports(e.kind, e.target))
            return nullptr;
        auto edits = parseObjectPatch(*host_.sim, e.target, payload, &lastError_);
        if (!edits) return nullptr;
        auto p = std::make_unique<PreparedObjectPatch>(host_, e.tick, std::move(*edits));
        last_ = p.get();
        return p;
    }
    // Non-owning view of the most recently prepared transaction (owned by the Session).
    PreparedObjectPatch* last() const { return last_; }
    const std::string& lastError() const { return lastError_; }
    void forget() { last_ = nullptr; }

private:
    ObjectPatchHost host_;
    PreparedObjectPatch* last_ = nullptr;
    std::string lastError_;
};

// Current values of the writable fields of one entity (MARKUP inspector): {"Component":{"field":value}} where a
// value is a decimal number (Fixed), an integer or [x,y,z]. Fields without a reader or absent on the entity are
// left out; a stale entity yields an empty object.
inline Json objectFieldValues(const Simulation& sim, Entity entity) {
    Json out = Json::object();
    if (!sim.world().alive(entity)) return out;
    for (const auto& f : sim.liveEditFields()) {
        if (!f.read) continue;
        std::vector<int64_t> v;
        if (!f.read(sim, entity, v) || v.size() != liveEditArity(f.kind)) continue;
        Json value;
        if (f.kind == LiveEditValue::Integer) value = Json::number(v[0]);
        else if (f.kind == LiveEditValue::Fixed) value = Json::number(Fixed::fromRaw(v[0]));
        else {
            value = Json::array();
            for (auto x : v) value.push(Json::number(Fixed::fromRaw(x)));
        }
        Json component = out[f.component].isObject() ? out[f.component] : Json::object();
        component.set(f.field, std::move(value));
        out.set(f.component, std::move(component));
    }
    return out;
}

// Read model for MARKUP/MCP: the writable fields of the running simulation.
inline Json objectPatchSchema(const Simulation& sim) {
    Json fields = Json::array();
    for (const auto& f : sim.liveEditFields()) {
        Json row = Json::object();
        row.set("component", Json::string(f.component));
        row.set("field", Json::string(f.field));
        row.set("title", Json::string(f.title));
        row.set("kind", Json::string(f.kind == LiveEditValue::Integer ? "integer"
                                     : f.kind == LiveEditValue::Vec3 ? "vec3" : "number"));
        row.set("readable", Json::fromBool(bool(f.read)));
        fields.push(std::move(row));
    }
    Json out = Json::object();
    out.set("fields", std::move(fields));
    out.set("spawn", Json::fromBool(sim.liveEditCanSpawn()));
    out.set("remove", Json::fromBool(sim.liveEditCanRemove()));
    return out;
}

} // namespace aiverse::livepatch
