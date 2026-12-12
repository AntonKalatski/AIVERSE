// Lockstep multiplayer module (engine/net/lockstep/Lockstep.h, docs/lockstep.md) for agents and Studio:
// the project's multiplayer mode, replay verification and desync diagnosis. Files stay inside the project.
#include <algorithm>
#include <filesystem>
#include "ReplayProject.h"
#include "Workspace.h"
#include "engine/data/JsonCompose.h"
#include "engine/game/GameCore.h"
#include "engine/net/lockstep/Desync.h"
#include "engine/net/lockstep/ProjectMultiplayer.h"
#include "engine/net/LockstepMode.h"
#include "engine/sim/Simulation.h"

namespace aiverse::editor {

namespace fs = std::filesystem;

// Shared with the time-travel ops (ReplayProject.h).
fs::path inProject(const Workspace& ws, const std::string& relative) {
    if (ws.project.dir.empty()) throw std::runtime_error("open a project first");
    const fs::path given(relative);   // rooted ("/x", "\\x") or drive-qualified ("C:x") paths are not project-relative on any OS
    if (relative.empty() || given.is_absolute() || given.has_root_name() || given.has_root_directory() || relative[0] == '/' || relative[0] == '\\') throw std::runtime_error("expected a project-relative path");
    const auto root = fs::weakly_canonical(ws.project.dir), target = fs::weakly_canonical(root / relative);
    const auto rel = target.lexically_relative(root);
    if (rel.empty() || *rel.begin() == "..") throw std::runtime_error("path escapes the project");
    return target;
}

// Replays name rules / map relative to the project (or absolute paths inside it). Only the game module is built here.
std::unique_ptr<Simulation> replaySim(const Workspace& ws, const Replay& rep) {
    if (rep.module != "game") throw std::runtime_error("replays of module '" + rep.module + "' are verified by their own host (aiverse_headless)");
    auto resolve = [&](const std::string& p) {
        const fs::path path(p);
        return path.is_absolute() ? inProject(ws, fs::weakly_canonical(path).lexically_relative(fs::weakly_canonical(ws.project.dir)).string())
                                  : inProject(ws, p);
    };
    const auto rules = resolve(rep.rulesPath), map = resolve(rep.mapPath);
    if (hashGameData(rules.string(), map.string()) != rep.dataHash) throw std::runtime_error("the project's rules or map changed since the replay was recorded");
    SimConfig cfg; cfg.seed = rep.seed; cfg.tickRate = rep.tickRate; cfg.inputDelayTicks = rep.inputDelay;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(readComposedJson(rules.string(), fileReader()), Json::parseFile(map.string()));
    return sim;
}

namespace {
using namespace aiverse::net::lockstep;

Json projectState(const Workspace& ws) {
    const auto mp = checkProjectMultiplayer(ws.project.manifest);
    Json j = Json::object();
    j.set("ok", Json::fromBool(mp.ok()));
    if (!mp.ok()) j.set("error", Json::string(mp.error));
    j.set("mode", Json::string(multiplayerModeName(mp.mode)));
    j.set("numericMode", Json::string(numericModeName(mp.numericMode)));
    j.set("numericModeSet", Json::fromBool(mp.numericModeSet));
    j.set("buildNumericMode", Json::string(numericModeName(kNumericMode)));
    j.set("lockstepInThisBuild", Json::fromBool(net::lockstepSupported()));
    return j;
}

Json sectionsJson(const DesyncDiff& d, size_t limit) {
    Json list = Json::array();
    for (size_t i = 0; i < d.sections.size() && i < limit; ++i) {
        const auto& s = d.sections[i];
        Json e = Json::object();
        e.set("kind", Json::string(s.kind == SectionDiff::Kind::Changed ? "changed" : s.kind == SectionDiff::Kind::OnlyA ? "onlyA" : "onlyB"));
        e.set("section", Json::string(s.name));
        if (s.id) e.set("id", Json::number(int64_t(s.id)));
        list.push(std::move(e));
    }
    return list;
}
} // namespace

void registerLockstepOps(Workspace& ws) {
    ws.registerOp({"lockstep_project_get",
        "The project's multiplayer mode (game.json multiplayer.mode: none | lockstep | authoritative) and numeric mode "
        "(simulation.numericMode; float when unset). ok=false with an error when lockstep is chosen without an explicit "
        "deterministic numeric mode. Also reports this build's numeric mode and whether it can run lockstep.",
        Json::parse(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) { return projectState(ws); }});

    ws.registerOp({"lockstep_project_set",
        "Choose the project's multiplayer mode: 'lockstep' (deterministic input lockstep with rollback, replays and desync "
        "detection; needs simulation.numericMode deterministic), 'authoritative' (server-authoritative, any numeric mode) or "
        "'none'. For lockstep without the deterministic mode pass setDeterministic=true to set simulation.numericMode too; "
        "otherwise the call is refused and nothing changes. Saved to game.json through set_manifest (undoable).",
        Json::parse(R"({"type":"object","properties":{"mode":{"type":"string","enum":["lockstep","authoritative","none"]},
            "setDeterministic":{"type":"boolean"}},"required":["mode"]})"),
        [&ws](const Json& p) {
            const std::string mode = p.getStr("mode");
            if (mode != "lockstep" && mode != "authoritative" && mode != "none") throw std::runtime_error("mode: lockstep, authoritative or none");
            Json next = ws.project.manifest;
            Json mp = next["multiplayer"].isObject() ? next["multiplayer"] : Json::object();
            mp.set("mode", Json::string(mode));
            next.set("multiplayer", mp);
            if (mode == "lockstep" && p.getBool("setDeterministic")) {
                Json sim = next["simulation"].isObject() ? next["simulation"] : Json::object();
                sim.set("numericMode", Json::string("deterministic"));
                next.set("simulation", sim);
            }
            const auto check = checkProjectMultiplayer(next);
            if (!check.ok()) { Json r = Json::object(); r.set("ok", Json::fromBool(false)); r.set("error", Json::string(check.error)); return r; }
            if (mode == "lockstep" && p.getBool("setDeterministic") && ws.project.manifest["simulation"]["numericMode"].str() != "deterministic") {
                Json q = Json::object(); q.set("path", Json::string("simulation.numericMode")); q.set("value", Json::string("deterministic"));
                const Json r = ws.call("set_manifest", q);
                if (r.has("error") || !r.getBool("ok", true)) return r;
            }
            Json q = Json::object(); q.set("path", Json::string("multiplayer.mode")); q.set("value", Json::string(mode));
            const Json r = ws.call("set_manifest", q);
            if (r.has("error") || !r.getBool("ok", true)) return r;
            return projectState(ws);
        }});

    ws.registerOp({"lockstep_replay_verify",
        "Re-simulate a replay file (project-relative .rpl: a server replay, a client recording or a desync replay) and check "
        "every recorded checksum. Returns ok, ticks, checkpoints checked and the first mismatching tick. Refuses replays this "
        "build cannot reproduce (other numeric mode; float replays from another build). Nothing is saved.",
        Json::parse(R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})"),
        [&ws](const Json& p) {
            Replay rep; std::string err;
            if (!rep.load(inProject(ws, p.getStr("path")).string(), &err)) throw std::runtime_error(err);
            if (!rep.playableHere(&err)) throw std::runtime_error(err);
            auto sim = replaySim(ws, rep);
            for (auto& c : rep.commands) sim->inject(c);
            size_t ci = 0; int64_t mismatch = -1;
            while (sim->tick() < rep.endTick && mismatch < 0) {
                sim->step();
                if (ci < rep.checksums.size() && rep.checksums[ci].first == sim->tick()) {
                    if (sim->checksum() != rep.checksums[ci].second) mismatch = sim->tick();
                    ++ci;
                }
            }
            const bool ok = mismatch < 0 && sim->checksum() == rep.finalChecksum;
            Json r = Json::object();
            r.set("ok", Json::fromBool(ok));
            r.set("ticks", Json::number(int64_t(sim->tick())));
            r.set("endTick", Json::number(int64_t(rep.endTick)));
            r.set("commands", Json::number(int64_t(rep.commands.size())));
            r.set("checkpoints", Json::number(int64_t(ci)));
            r.set("numericMode", Json::string(numericModeName(rep.numericMode)));
            if (mismatch >= 0) r.set("firstMismatchTick", Json::number(mismatch));
            return r;
        }});

    ws.registerOp({"lockstep_desync_report",
        "Write a desync report (per-section state hashes at a tick, engine/net/lockstep/Desync.h) by replaying a project-relative "
        "replay on this machine to 'tick' (default: its end). detail 2 adds one section per entity; withState keeps the save "
        "state. 'out' is the project-relative report path (.desync).",
        Json::parse(R"({"type":"object","properties":{"replay":{"type":"string"},"tick":{"type":"integer"},"out":{"type":"string"},
            "detail":{"type":"integer","enum":[1,2]},"withState":{"type":"boolean"},"label":{"type":"string"}},"required":["replay","out"]})"),
        [&ws](const Json& p) {
            Replay rep; std::string err;
            if (!rep.load(inProject(ws, p.getStr("replay")).string(), &err)) throw std::runtime_error(err);
            const auto out = inProject(ws, p.getStr("out"));
            DesyncReport report;
            const uint32_t tick = uint32_t(std::clamp<int64_t>(p.getInt("tick", int64_t(rep.endTick)), 0, int64_t(rep.endTick)));
            if (!captureDesyncFromReplay(rep, tick, [&ws](const Replay& r) { return replaySim(ws, r); }, report,
                                         p.getInt("detail", 2) >= 2 ? 2 : 1, p.getBool("withState"), &err))
                throw std::runtime_error(err);
            report.label = p.getStr("label", p.getStr("replay"));
            fs::create_directories(out.parent_path());
            if (!report.save(out.string())) throw std::runtime_error("cannot write the report");
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("tick", Json::number(int64_t(report.tick)));
            r.set("checksum", Json::string(std::to_string(report.checksum)));
            r.set("sections", Json::number(int64_t(report.sections.entries.size())));
            return r;
        }});

    ws.registerOp({"lockstep_desync_diff",
        "Compare two desync reports (project-relative .desync files from two machines, or a machine and the server's verdict "
        "run): which state sections differ, in hashing order (detail-2 reports name entity ids). comparable=false when the "
        "reports are for different ticks, data or seeds.",
        Json::parse(R"({"type":"object","properties":{"a":{"type":"string"},"b":{"type":"string"},"limit":{"type":"integer"}},"required":["a","b"]})"),
        [&ws](const Json& p) {
            DesyncReport a, b; std::string err;
            if (!a.load(inProject(ws, p.getStr("a")).string(), &err) || !b.load(inProject(ws, p.getStr("b")).string(), &err)) throw std::runtime_error(err);
            const auto d = diffDesync(a, b);
            Json r = Json::object();
            r.set("comparable", Json::fromBool(d.comparable));
            if (!d.comparable) r.set("problem", Json::string(d.problem));
            r.set("checksumsDiffer", Json::fromBool(d.checksumsDiffer));
            r.set("differingSections", Json::number(int64_t(d.sections.size())));
            r.set("sections", sectionsJson(d, size_t(std::clamp<int64_t>(p.getInt("limit", 50), 1, 1000))));
            r.set("labelA", Json::string(a.label)); r.set("labelB", Json::string(b.label));
            r.set("tick", Json::number(int64_t(a.tick)));
            return r;
        }});
}

} // namespace aiverse::editor
