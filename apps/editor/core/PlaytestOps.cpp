// Agent playtest for agents and Studio (engine/playtest/Playtest.h, engine/game/PlaytestHost.h, docs/playtest.md):
// bots play the open map over several seeds through the ordinary player command stream; the shared observer reports
// crashes (exceptions), script errors, stuck objects, dead ends, idle players, frozen worlds, timeouts and
// nondeterminism, with a top-down frame per incident and a replay per run, plus bot-vs-bot balance numbers.
// Writes only into a project-relative output folder (default playtest/latest); game data is never changed.
// Hard crashes (signals) and hangs are caught by the out-of-process driver tools/playtest/playtest.py instead.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include "NativeBuildOps.h"
#include "SimTools.h"
#include "Workspace.h"
#include "engine/game/GameCore.h"
#include "engine/game/PlaytestHost.h"
#include "engine/playtest/Playtest.h"

namespace aiverse::editor {

namespace {
namespace fs = std::filesystem;

fs::path outDir(const Workspace& ws, const std::string& relative) {
    if (ws.project.dir.empty()) throw std::runtime_error("open a project first");
    const fs::path given(relative);
    if (relative.empty() || given.is_absolute() || given.has_root_name() || given.has_root_directory() || relative[0] == '/' || relative[0] == '\\')
        throw std::runtime_error("out: expected a project-relative folder");
    const auto root = fs::weakly_canonical(ws.project.dir), target = fs::weakly_canonical(root / relative);
    const auto rel = target.lexically_relative(root);
    if (rel.empty() || *rel.begin() == ".." || rel == ".") throw std::runtime_error("out: path escapes the project");
    return target;
}

std::string relToProject(const Workspace& ws, const std::string& path) {
    std::error_code ec;
    auto r = fs::relative(path, ws.project.dir, ec);
    return ec || r.empty() ? fs::path(path).filename().generic_string() : r.generic_string();
}

void writeFile(const fs::path& p, const std::string& text) {
    std::ofstream f(p, std::ios::binary);
    f << text;
    if (!f) throw std::runtime_error("cannot write " + p.filename().string());
}

Json brief(const Json& summary, const std::vector<Json>& runs, const std::string& out) {
    Json r = Json::object();
    r.set("ok", Json::fromBool(!summary.getBool("failed")));
    r.set("summary", Json::string(summary.getStr("headline")));
    r.set("out", Json::string(out));
    r.set("report", Json::string(out + "/report.html"));
    r.set("reportMarkdown", Json::string(out + "/report.md"));
    r.set("classes", summary["classes"]);
    r.set("incidents", summary["incidents"]);
    r.set("slots", summary["slots"]);
    r.set("imbalance", summary["imbalance"]);
    r.set("seconds", summary["seconds"]);
    Json list = Json::array();
    for (auto& run : runs) {
        Json j = Json::object();
        j.set("seed", Json::number(run.getInt("seed")));
        j.set("class", Json::string(playtest::classify(run)));
        j.set("winner", Json::string(run.getStr("winner")));
        j.set("seconds", Json::number(run["seconds"].toDouble(), 1));
        if (run.has("replay")) j.set("replay", Json::string(out + "/" + run.getStr("replay")));
        Json inc = Json::array();
        for (auto& i : run["incidents"].items()) {
            Json k = Json::object();
            k.set("kind", i["kind"]); k.set("second", i["second"]); k.set("detail", i["detail"]);
            if (i.has("player")) k.set("player", i["player"]);
            if (i.has("pos")) k.set("pos", i["pos"]);
            if (i.has("frame")) k.set("frame", Json::string(out + "/" + i.getStr("frame")));
            inc.push(k);
        }
        j.set("incidents", inc);
        list.push(j);
    }
    r.set("runs", list);
    return r;
}

Json run(Workspace& ws, const Json& p) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open (open_game)");
    const int runs = int(std::clamp<int64_t>(p.getInt("runs", 4), 1, 32));
    const int64_t firstSeed = std::max<int64_t>(0, p.getInt("seed", 1));
    const std::string outRel = p.getStr("out", "playtest/latest");
    const fs::path out = outDir(ws, outRel);
    fs::create_directories(out / "frames");
    fs::create_directories(out / "replays");
    fs::create_directories(out / "runs");
    for (auto& e : fs::directory_iterator(out / "runs")) if (e.path().extension() == ".json") fs::remove(e.path());
    const Json simMap = mapForSim(ws.map.toJson(), ws.project.dir);
    const std::string mapStem = ws.map.path.empty() ? "map" : fs::path(ws.map.path).stem().string();
    game::PlaytestMatchOptions o;
    o.seconds = std::clamp(p["seconds"].toDouble(900), 10.0, 7200.0);
    o.difficulty = int(p.getInt("difficulty", 1));
    o.rulesPath = relToProject(ws, ws.project.rulesPath());
    o.mapPath = ws.map.path.empty() ? "" : relToProject(ws, ws.map.path);
    if (!ws.map.path.empty() && !ws.map.dirty) o.dataHash = hashGameData(ws.project.rulesPath(), ws.map.path);
    o.observer.passiveSlots = game::passiveSlotsOfMap(simMap);
    if (p.has("stuckSeconds")) o.observer.stuckSeconds = std::max(1.0, p["stuckSeconds"].toDouble());
    if (p.has("deadEndSeconds")) o.observer.deadEndSeconds = std::max(1.0, p["deadEndSeconds"].toDouble());
    if (p.has("idleSeconds")) o.observer.idleSeconds = std::max(1.0, p["idleSeconds"].toDouble());
    if (p.has("frozenSeconds")) o.observer.frozenSeconds = std::max(1.0, p["frozenSeconds"].toDouble());
    o.observer.frames = p.getBool("frames", true);
    const bool twin = p.getBool("checkDeterminism", true);
    std::vector<Json> results;
    for (int k = 0; k < runs; ++k) {
        const uint64_t seed = uint64_t(firstSeed + k);
        SimConfig cfg;
        cfg.seed = seed;
        auto make = [&]() {
            auto s = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
            s->setup(ws.project.simRules(simMap), simMap);
            return s;
        };
        if (twin) o.makeTwin = make; else o.makeTwin = nullptr;
        const std::string id = mapStem + "-s" + std::to_string(seed);
        Json runJson;
        try {
            auto sim = make();
            auto res = game::runPlaytestMatch(*sim, seed, o, "frames/" + id + "-");
            for (auto& f : res.frames) {
                std::ofstream fs_(out / "frames" / (id + "-" + f.label + ".png"), std::ios::binary);
                fs_.write(reinterpret_cast<const char*>(f.png.data()), std::streamsize(f.png.size()));
            }
            if (res.replay.save((out / "replays" / (id + ".rpl")).string())) res.run.set("replay", Json::string("replays/" + id + ".rpl"));
            runJson = res.run;
        } catch (const std::exception& e) {   // setup failed: the match never started
            runJson = Json::object();
            runJson.set("schema", Json::string("aiverse.playtest.run/1"));
            runJson.set("seed", Json::number(int64_t(seed)));
            runJson.set("winner", Json::string("none (crash)"));
            runJson.set("players", Json::array());
            runJson.set("frames", Json::array());
            Json inc = Json::array(), i = Json::object();
            i.set("kind", Json::string("crash")); i.set("failure", Json::fromBool(true)); i.set("tick", Json::number(int64_t(0)));
            i.set("second", Json::number(0.0, 1)); i.set("detail", Json::string(std::string("setup failed: ") + e.what()));
            inc.push(i);
            runJson.set("incidents", inc);
        }
        runJson.set("id", Json::string(id));
        runJson.set("map", Json::string(o.mapPath.empty() ? mapStem : o.mapPath));
        runJson.set("repro", Json::string("playtest_run {\"seed\": " + std::to_string(seed) + ", \"runs\": 1, \"seconds\": " +
                                          std::to_string(int(o.seconds)) + "}"));
        writeFile(out / "runs" / (id + ".json"), runJson.dump());
        results.push_back(std::move(runJson));
    }
    const Json summary = playtest::summarize(results);
    writeFile(out / "summary.json", summary.dump());
    writeFile(out / "report.md", playtest::reportMarkdown(summary, results));
    writeFile(out / "report.html", playtest::reportHtml(summary, results));
    Json r = brief(summary, results, fs::path(outRel).generic_string());
    if (ws.map.dirty) r.set("note", Json::string("the open map has unsaved changes: the matches used them, but the replays name the saved file"));
    return r;
}

Json report(Workspace& ws, const Json& p) {
    const std::string outRel = p.getStr("out", "playtest/latest");
    const fs::path out = outDir(ws, outRel);
    if (!fs::is_regular_file(out / "summary.json")) throw std::runtime_error("no playtest report in " + outRel + " (playtest_run)");
    std::vector<Json> runs;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(out / "runs")) if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) runs.push_back(Json::parseFile(f.string()));
    return brief(Json::parseFile((out / "summary.json").string()), runs, fs::path(outRel).generic_string());
}
} // namespace

void registerPlaytestOps(Workspace& ws) {
    registerNativeSimulationCheck(ws, {"playtest_run",
        "Agent playtest of the open map: bots play 'runs' matches over consecutive seeds through the ordinary player command "
        "stream and an observer reports crashes (exceptions), script errors, stuck objects (trying to move but not getting "
        "anywhere), dead ends (a player keeps commanding but nothing of theirs changes), idle players, a frozen world, "
        "matches without a winner and nondeterminism (each replay is re-simulated). Every incident gets a top-down frame; "
        "every run gets a replay (lockstep_replay_verify) and a repro. Also bot-vs-bot balance: win rate per slot with a "
        "95% interval and an imbalance flag, match length. Writes report.html / report.md / summary.json, frames and "
        "replays into the project-relative folder 'out' (default playtest/latest); game data is not changed. Hard crashes "
        "and hangs of the process are caught by tools/playtest/playtest.py over aiverse_headless instead.",
        Json::parse(R"({"type":"object","properties":{"runs":{"type":"integer","description":"1..32, default 4"},"seed":{"type":"integer"},
            "seconds":{"type":"number","description":"game-time limit per match, default 900"},"difficulty":{"type":"integer","description":"0 easy, 1 normal, 2 hard"},
            "stuckSeconds":{"type":"number","description":"default 30"},"deadEndSeconds":{"type":"number","description":"default 180"},
            "idleSeconds":{"type":"number","description":"default 240"},"frozenSeconds":{"type":"number","description":"default 90"},
            "frames":{"type":"boolean","description":"incident and timeline frames, default true"},
            "checkDeterminism":{"type":"boolean","description":"re-simulate each replay, default true"},
            "out":{"type":"string","description":"project-relative output folder, default playtest/latest"}}})"),
        [&ws](const Json& p) { return run(ws, p); }});
    ws.registerOp({"playtest_report_get",
        "The last agent playtest report in a project-relative folder (default playtest/latest): headline, run classes, "
        "incidents with their frames, balance per slot and the report page paths. Nothing runs.",
        Json::parse(R"({"type":"object","properties":{"out":{"type":"string"}}})"),
        [&ws](const Json& p) { return report(ws, p); }});
}

} // namespace aiverse::editor
