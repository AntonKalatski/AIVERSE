// Time-travel debugger (engine/net/lockstep/TimeTravel.h, docs/time-travel.md) for agents and the Studio
// "Time Travel" panel: open a project replay, move to any tick, read the simulation state there (sections, components,
// values), find the first tick where two runs differ and what differs, compare with another machine's checksum trace,
// and check that snapshot restores and saves reproduce the straight run. Files stay inside the project; nothing here
// changes the project or the map.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include "ReplayProject.h"
#include "Workspace.h"
#include "engine/net/lockstep/TimeTravel.h"
#include "engine/sim/Simulation.h"

namespace aiverse::editor {

namespace {
namespace fs = std::filesystem;
using namespace aiverse::net::lockstep;

// One debugger per workspace: replay A (the one being inspected) and optionally replay B (the one compared with).
struct Debugger {
    std::string project;
    std::string pathA, pathB;
    ReplaySession a, b;
};

Debugger& debuggerOf(const Workspace& ws) {
    static std::map<const Workspace*, Debugger> all;
    auto& d = all[&ws];
    if (d.project != ws.project.dir) { d.a.close(); d.b.close(); d.pathA.clear(); d.pathB.clear(); d.project = ws.project.dir; }
    return d;
}

Replay loadReplay(const Workspace& ws, const std::string& path) {
    Replay rep; std::string err;
    if (!rep.load(inProject(ws, path).string(), &err)) throw std::runtime_error(err);
    return rep;
}

void openSession(const Workspace& ws, ReplaySession& s, const std::string& path, uint32_t keyInterval) {
    const Replay rep = loadReplay(ws, path);
    std::string err;
    if (!s.open(rep, [&ws](const Replay& r) { return replaySim(ws, r); }, &err, keyInterval, 64)) throw std::runtime_error(err);
}

ReplaySession& sessionA(Debugger& d) {
    if (!d.a.isOpen()) throw std::runtime_error("open a replay first (timetravel_open)");
    return d.a;
}

Json hex(uint64_t v) { char b[24]; std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v)); return Json::string(b); }

Json valueJson(const HashSections::Value& v, const std::vector<std::string>& labels) {
    Json j = Json::object();
    if (v.label && v.label < labels.size()) j.set("component", Json::string(labels[v.label]));
    j.set("kind", Json::string(std::string(1, v.kind)));
    j.set("value", Json::string(formatHashValue(v)));
    return j;
}

Json status(Debugger& d) {
    Json j = Json::object();
    j.set("open", Json::fromBool(d.a.isOpen()));
    if (!d.a.isOpen()) return j;
    auto& a = d.a;
    j.set("replay", Json::string(d.pathA));
    j.set("tick", Json::number(int64_t(a.tick())));
    j.set("endTick", Json::number(int64_t(a.endTick())));
    j.set("tickRate", Json::number(int64_t(a.replay().tickRate)));
    j.set("checksum", hex(a.checksum()));
    if (auto rec = a.recordedChecksum()) {
        j.set("recordedChecksum", hex(*rec));
        j.set("matchesRecording", Json::fromBool(*rec == a.checksum()));
    }
    j.set("keyframes", Json::number(int64_t(a.keyframes())));
    j.set("commandsHere", Json::number(int64_t(a.commandsIn(a.tick(), a.tick()).size())));
    j.set("numericMode", Json::string(numericModeName(a.replay().numericMode)));
    if (d.b.isOpen()) {
        Json b = Json::object();
        b.set("replay", Json::string(d.pathB));
        b.set("tick", Json::number(int64_t(d.b.tick())));
        b.set("endTick", Json::number(int64_t(d.b.endTick())));
        b.set("checksum", hex(d.b.checksum()));
        b.set("equal", Json::fromBool(d.b.tick() == a.tick() && d.b.checksum() == a.checksum()));
        j.set("compare", b);
    }
    return j;
}

Json timeline(const Replay& rep) {
    // Recorded checkpoints (at most 400, evenly sampled) and the ticks with commands, for the Studio timeline.
    Json cps = Json::array();
    const size_t n = rep.checksums.size(), step = std::max<size_t>(1, (n + 399) / 400);
    for (size_t i = 0; i < n; i += step) cps.push(Json::number(int64_t(rep.checksums[i].first)));
    Json cmds = Json::array();
    uint32_t last = UINT32_MAX; size_t count = 0;
    for (const auto& c : rep.commands) {
        if (c.tick == last) continue;
        last = c.tick;
        if (++count > 2000) break;
        cmds.push(Json::number(int64_t(c.tick)));
    }
    Json j = Json::object();
    j.set("checkpoints", cps);
    j.set("commandTicks", cmds);
    j.set("commands", Json::number(int64_t(rep.commands.size())));
    return j;
}

Json divergenceJson(const Divergence& v, size_t limit) {
    Json j = Json::object();
    j.set("comparable", Json::fromBool(v.comparable));
    if (!v.comparable) { j.set("problem", Json::string(v.problem)); return j; }
    j.set("diverged", Json::fromBool(v.diverged));
    j.set("tick", Json::number(int64_t(v.tick)));
    j.set("lastEqualTick", Json::number(int64_t(v.lastEqualTick)));
    j.set("comparedTicks", Json::number(int64_t(v.comparedTicks)));
    if (v.diverged) { j.set("checksumA", hex(v.checksumA)); j.set("checksumB", hex(v.checksumB)); }
    if (!v.hasDiff) return j;
    Json list = Json::array();
    for (size_t i = 0; i < v.diff.sections.size() && i < limit; ++i) {
        const auto& s = v.diff.sections[i];
        Json e = Json::object();
        e.set("kind", Json::string(s.kind == SectionDiff::Kind::Changed ? "changed" : s.kind == SectionDiff::Kind::OnlyA ? "onlyA" : "onlyB"));
        e.set("section", Json::string(s.name));
        if (s.id) e.set("id", Json::number(int64_t(s.id)));
        if (s.hasValue) {
            if (!s.label.empty()) e.set("component", Json::string(s.label));
            e.set("valueIndex", Json::number(int64_t(s.valueIndex)));
            e.set("valueA", Json::string(s.valueIndex < s.valuesA ? formatHashValue(s.valueA) : "(none)"));
            e.set("valueB", Json::string(s.valueIndex < s.valuesB ? formatHashValue(s.valueB) : "(none)"));
        }
        list.push(std::move(e));
    }
    j.set("differingSections", Json::number(int64_t(v.diff.sections.size())));
    j.set("sections", list);
    j.set("summary", Json::string(formatDesyncDiff(v.diff, 12)));
    return j;
}

uint32_t tickParam(const Json& p, const char* key, uint32_t def) {
    return uint32_t(std::clamp<int64_t>(p.getInt(key, int64_t(def)), 0, int64_t(UINT32_MAX)));
}
} // namespace

void registerTimeTravelOps(Workspace& ws) {
    ws.registerOp({"timetravel_open",
        "Open a project replay (.rpl: a lockstep server replay, a client recording, a desync replay or an aiverse_headless "
        "--record file) in the time-travel debugger, at tick 0. 'compare' opens a second replay of the same match (same data "
        "and seed) to find where the two runs part (timetravel_find_divergence). Returns the status and the timeline "
        "(recorded checkpoints, ticks with commands). Refuses replays this build cannot reproduce. Nothing is saved.",
        Json::parse(R"({"type":"object","properties":{"replay":{"type":"string"},"compare":{"type":"string"},
            "keyframeInterval":{"type":"integer","minimum":1}},"required":["replay"]})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            const uint32_t key = uint32_t(std::clamp<int64_t>(p.getInt("keyframeInterval", 100), 1, 100000));
            d.b.close(); d.pathB.clear();
            openSession(ws, d.a, p.getStr("replay"), key);
            d.pathA = p.getStr("replay");
            if (!p.getStr("compare").empty()) {
                openSession(ws, d.b, p.getStr("compare"), key);
                d.pathB = p.getStr("compare");
            }
            Json r = status(d);
            r.set("timeline", timeline(d.a.replay()));
            return r;
        }});

    ws.registerOp({"timetravel_status",
        "The time-travel debugger's state: open replay, current tick, end tick, checksum here and the recorded checksum when "
        "the replay has a checkpoint at this tick (matchesRecording), keyframes, commands at this tick, and the compared "
        "replay's checksum at the same tick. 'timeline' adds the recorded checkpoints and command ticks.",
        Json::parse(R"({"type":"object","properties":{"timeline":{"type":"boolean"}}})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            Json r = status(d);
            if (p.getBool("timeline") && d.a.isOpen()) r.set("timeline", timeline(d.a.replay()));
            return r;
        }});

    ws.registerOp({"timetravel_seek",
        "Move the debugger to 'tick' or by 'delta' ticks (negative = back). Back restores the nearest keyframe and re-runs "
        "the ticks after it; forward steps. The compared replay moves to the same tick. Returns the status.",
        Json::parse(R"({"type":"object","properties":{"tick":{"type":"integer","minimum":0},"delta":{"type":"integer"}}})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            auto& a = sessionA(d);
            if (p.has("tick")) a.seek(tickParam(p, "tick", 0));
            else a.step(p.getInt("delta", 1));
            if (d.b.isOpen()) d.b.seek(a.tick());
            return status(d);
        }});

    ws.registerOp({"timetravel_state",
        "The simulation state at the debugger's tick: the sections of the checksum pass (sim.*, game.*, ecs.persistent.*; "
        "detail 2 adds one section per entity) with every hashed value and the component it belongs to (Unit, Transform, "
        "Combat, ... where the module names them). 'filter' keeps sections whose name or entity id contains the text; "
        "'replay': 'b' reads the compared replay. Paged by offset/limit; values per section capped by maxValues.",
        Json::parse(R"({"type":"object","properties":{"detail":{"type":"integer","enum":[1,2]},"filter":{"type":"string"},
            "offset":{"type":"integer","minimum":0},"limit":{"type":"integer","minimum":1},"maxValues":{"type":"integer","minimum":0},
            "replay":{"type":"string","enum":["a","b"]}}})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            sessionA(d);
            auto& s = p.getStr("replay", "a") == "b" ? d.b : d.a;
            if (!s.isOpen()) throw std::runtime_error("no compared replay is open");
            const auto rep = s.capture(p.getInt("detail", 2) >= 2 ? 2 : 1, true);
            const std::string filter = p.getStr("filter");
            const size_t offset = size_t(std::max<int64_t>(0, p.getInt("offset", 0)));
            const size_t limit = size_t(std::clamp<int64_t>(p.getInt("limit", 100), 1, 2000));
            const size_t maxValues = size_t(std::clamp<int64_t>(p.getInt("maxValues", 48), 0, 4096));
            Json list = Json::array();
            size_t matched = 0;
            for (const auto& e : rep.sections.entries) {
                if (!filter.empty() && e.name.find(filter) == std::string::npos && (e.id == 0 || std::to_string(e.id).find(filter) == std::string::npos)) continue;
                if (matched++ < offset || list.size() >= limit) continue;
                Json j = Json::object();
                j.set("section", Json::string(e.name));
                if (e.id || e.level >= 2) j.set("id", Json::number(int64_t(e.id)));
                j.set("hash", hex(e.hash));
                j.set("valueCount", Json::number(int64_t(e.values.size())));
                Json vals = Json::array();
                for (size_t i = 0; i < e.values.size() && i < maxValues; ++i) vals.push(valueJson(e.values[i], rep.sections.labels));
                j.set("values", vals);
                list.push(std::move(j));
            }
            Json r = Json::object();
            r.set("tick", Json::number(int64_t(rep.tick)));
            r.set("checksum", hex(rep.checksum));
            r.set("total", Json::number(int64_t(matched)));
            r.set("offset", Json::number(int64_t(offset)));
            r.set("sections", list);
            return r;
        }});

    ws.registerOp({"timetravel_commands",
        "Recorded commands (player inputs) of the open replay that execute in [from, to] (default: the current tick): tick, "
        "player, type, units, target, param. At most 'limit' entries.",
        Json::parse(R"({"type":"object","properties":{"from":{"type":"integer","minimum":0},"to":{"type":"integer","minimum":0},
            "limit":{"type":"integer","minimum":1}}})"),
        [&ws](const Json& p) {
            auto& a = sessionA(debuggerOf(ws));
            const uint32_t from = tickParam(p, "from", a.tick()), to = tickParam(p, "to", p.has("from") ? from : a.tick());
            const size_t limit = size_t(std::clamp<int64_t>(p.getInt("limit", 200), 1, 5000));
            const auto cmds = a.commandsIn(from, to);
            Json list = Json::array();
            for (size_t i = 0; i < cmds.size() && i < limit; ++i) {
                const auto& c = cmds[i];
                Json j = Json::object();
                j.set("tick", Json::number(int64_t(c.tick)));
                j.set("player", Json::number(int64_t(c.player)));
                j.set("type", Json::number(int64_t(c.type)));
                j.set("seq", Json::number(int64_t(c.seq)));
                j.set("units", Json::number(int64_t(c.units.size())));
                if (c.target != kNullEntity) j.set("target", Json::number(int64_t(c.target.packed())));
                if (c.param) j.set("param", Json::number(c.param));
                if (!c.args.empty()) j.set("args", Json::number(int64_t(c.args.size())));
                list.push(std::move(j));
            }
            Json r = Json::object();
            r.set("from", Json::number(int64_t(from))); r.set("to", Json::number(int64_t(to)));
            r.set("total", Json::number(int64_t(cmds.size())));
            r.set("commands", list);
            return r;
        }});

    ws.registerOp({"timetravel_find_divergence",
        "Find the first tick where the open replay (A) and the compared replay (B, timetravel_open 'compare') differ: both are "
        "stepped side by side comparing checksums every 'stride' ticks, then narrowed to the exact tick, where the state is "
        "diffed: the sections, entities, components and first differing value. Both replays stay at that tick.",
        Json::parse(R"({"type":"object","properties":{"from":{"type":"integer","minimum":0},"to":{"type":"integer","minimum":0},
            "stride":{"type":"integer","minimum":1},"detail":{"type":"integer","enum":[1,2]},"limit":{"type":"integer","minimum":1}}})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            auto& a = sessionA(d);
            if (!d.b.isOpen()) throw std::runtime_error("open a second replay with timetravel_open 'compare' first");
            const auto v = findFirstDivergence(a, d.b, tickParam(p, "from", 0), tickParam(p, "to", kToEnd),
                                               tickParam(p, "stride", 1), p.getInt("detail", 2) >= 2 ? 2 : 1);
            Json r = divergenceJson(v, size_t(std::clamp<int64_t>(p.getInt("limit", 50), 1, 1000)));
            r.set("status", status(d));
            return r;
        }});

    ws.registerOp({"timetravel_trace_write",
        "Write this machine's checksum of every tick of the open replay (a .trace file, project-relative 'out') so another "
        "machine can find the exact tick where its run of the same replay differs (timetravel_trace_compare).",
        Json::parse(R"({"type":"object","properties":{"out":{"type":"string"},"from":{"type":"integer","minimum":0},
            "to":{"type":"integer","minimum":0},"label":{"type":"string"}},"required":["out"]})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            auto& a = sessionA(d);
            const auto out = inProject(ws, p.getStr("out"));
            auto t = traceReplay(a, tickParam(p, "from", 0), tickParam(p, "to", kToEnd));
            t.label = p.getStr("label", d.pathA);
            fs::create_directories(out.parent_path());
            if (!t.save(out.string())) throw std::runtime_error("cannot write the trace");
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("startTick", Json::number(int64_t(t.startTick)));
            r.set("ticks", Json::number(int64_t(t.checksums.size())));
            r.set("status", status(d));
            return r;
        }});

    ws.registerOp({"timetravel_trace_compare",
        "Compare this machine's run of the open replay with another machine's checksum trace (project-relative 'trace'): the "
        "exact first divergent tick. The debugger stays there; with 'reportOut' a desync report with values is written at "
        "that tick, to diff with the other machine's report at the same tick (lockstep_desync_diff).",
        Json::parse(R"({"type":"object","properties":{"trace":{"type":"string"},"reportOut":{"type":"string"}},"required":["trace"]})"),
        [&ws](const Json& p) {
            auto& d = debuggerOf(ws);
            auto& a = sessionA(d);
            ChecksumTrace t; std::string err;
            if (!t.load(inProject(ws, p.getStr("trace")).string(), &err)) throw std::runtime_error(err);
            const auto v = compareTrace(a, t);
            Json r = divergenceJson(v, 0);
            r.set("traceLabel", Json::string(t.label));
            r.set("traceBuild", Json::string(t.buildId));
            if (v.diverged && !p.getStr("reportOut").empty()) {
                const auto out = inProject(ws, p.getStr("reportOut"));
                auto report = a.capture(2, true);
                report.label = d.pathA;
                fs::create_directories(out.parent_path());
                if (!report.save(out.string())) throw std::runtime_error("cannot write the report");
                r.set("report", Json::string(p.getStr("reportOut")));
            }
            r.set("status", status(d));
            return r;
        }});

    ws.registerOp({"timetravel_restore_check",
        "Hidden-state check on a project replay: run it straight and, every 'every' ticks, restore a second simulation from "
        "that state ('kind' snapshot = rollback / seeking restore, save = save-state round trip) and step both 'window' ticks. "
        "Reports the first restore whose continuation differs, the tick and what differs (state kept outside the snapshot or "
        "the save). Does not touch the open debugger session.",
        Json::parse(R"({"type":"object","properties":{"replay":{"type":"string"},"kind":{"type":"string","enum":["snapshot","save"]},
            "every":{"type":"integer","minimum":1},"window":{"type":"integer","minimum":1},"to":{"type":"integer","minimum":0}},"required":["replay"]})"),
        [&ws](const Json& p) {
            const Replay rep = loadReplay(ws, p.getStr("replay"));
            const auto kind = p.getStr("kind", "snapshot") == "save" ? RestoreKind::Save : RestoreKind::Snapshot;
            const auto c = checkRestore(rep, [&ws](const Replay& r) { return replaySim(ws, r); }, kind,
                                        tickParam(p, "every", 100), tickParam(p, "window", 20), tickParam(p, "to", kToEnd));
            Json r = Json::object();
            r.set("ok", Json::fromBool(c.ok));
            r.set("kind", Json::string(kind == RestoreKind::Save ? "save" : "snapshot"));
            r.set("restores", Json::number(int64_t(c.restores)));
            if (!c.problem.empty()) r.set("problem", Json::string(c.problem));
            if (c.divergence.diverged) {
                r.set("restoredAt", Json::number(int64_t(c.restoredAt)));
                r.set("divergence", divergenceJson(c.divergence, 50));
            } else r.set("checkedTicks", Json::number(int64_t(c.divergence.comparedTicks)));
            return r;
        }});

    ws.registerOp({"timetravel_close",
        "Close the time-travel debugger's replays and free their keyframes.",
        Json::parse(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) {
            auto& d = debuggerOf(ws);
            d.a.close(); d.b.close(); d.pathA.clear(); d.pathB.clear();
            return status(d);
        }});
}

} // namespace aiverse::editor
