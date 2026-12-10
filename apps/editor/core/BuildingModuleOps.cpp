// Building functional modules (doors, gates, operable windows, sliding roof):
//  * building_module_simulate - headless run of the REAL runtime owners for a
//    style + recipe and a scripted open/close/toggle sequence with speeds;
//    returns the per-tick ECS module states, collision/nav checks, events and
//    replay/restore checksum parity. Read-only: writes no project file.
//  * building_module_list - live module states/events of a running play
//    session through the host's "building.modules" diagnostic channel.
#include "BuildingBridgeOps.h"
#include "engine/buildings/BuildingModuleRuntime.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace aiverse::editor {
namespace {

using namespace aiverse::building;
using namespace aiverse::lib::systems;

bool safeName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (unsigned char c : s)
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    return true;
}
std::string readText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + p.filename().string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
fs::path engineAssets(const Workspace& ws, const char* folder) {
    if (ws.engineDir.empty()) throw std::runtime_error("engine directory is not configured");
    return fs::path(ws.engineDir) / "engine" / "assets" / folder;
}
uint64_t parseSceneId(const std::string& raw) {
    if (raw.empty() || raw.size() > 19 || raw[0] == '0') throw std::runtime_error("Invalid building scene ID");
    uint64_t id = 0;
    for (char c : raw) {
        if (c < '0' || c > '9' || id > (uint64_t(INT64_MAX) - uint64_t(c - '0')) / 10)
            throw std::runtime_error("Invalid building scene ID");
        id = id * 10 + uint64_t(c - '0');
    }
    return id;
}

Json simulate(const Workspace& ws, const Json& p) {
    BuildingModuleSandboxOptions o;
    const std::string style = p.getStr("style");
    if (!safeName(style)) throw std::runtime_error("invalid style id");
    const fs::path styleFile = engineAssets(ws, "building-styles") / (style + ".json");
    if (!fs::is_regular_file(styleFile)) throw std::runtime_error("unknown building style: " + style);
    o.styleJson = readText(styleFile);
    if (p.has("recipe")) {
        o.recipe = readFunctionalBuildingRecipe(p["recipe"], "recipe");
    } else {
        const std::string name = p.getStr("recipeFile", "functional-modules");
        if (!safeName(name)) throw std::runtime_error("invalid recipe file name");
        const fs::path file = engineAssets(ws, "building-recipes") / (name + ".json");
        if (!fs::is_regular_file(file)) throw std::runtime_error("unknown building recipe: " + name);
        o.recipe = readFunctionalBuildingRecipe(Json::parse(readText(file)), "building-recipes/" + name);
    }
    o.ticks = uint32_t(p.getInt("ticks", 80));
    o.tickRate = uint32_t(p.getInt("tickRate", 20));
    o.defaultStepPermille = uint16_t(p.getInt("defaultSpeed", 100));
    o.sampleEvery = uint32_t(p.getInt("sampleEvery", 1));
    o.verifyReplay = p.getBool("verifyReplay", true);
    const Json& script = p["script"];
    for (size_t i = 0; script.isArray() && i < script.size(); ++i) {
        const Json& s = script[i];
        BuildingModuleScriptStep step;
        step.tick = uint32_t(s.getInt("tick", 0));
        step.socketId = s.getStr("socket");
        if (!parseBuildingModuleAction(s.getStr("action", "toggle"), step.action))
            throw std::runtime_error("script action must be open, close or toggle");
        if (s.has("durationMs")) step.stepPermille = buildingModuleStepForDuration(uint32_t(s.getInt("durationMs", 0)), o.tickRate);
        else {
            const int64_t speed = s.getInt("speed", 0);
            if (speed < 0 || speed > kBuildingModuleMaxStep) throw std::runtime_error("speed must be 0..250 permille per tick");
            step.stepPermille = uint16_t(speed);
        }
        o.script.push_back(std::move(step));
    }
    const Json& blockers = p["blockers"];
    for (size_t i = 0; blockers.isArray() && i < blockers.size(); ++i) {
        const Json& b = blockers[i];
        o.blockers.push_back({b.getStr("socket"), uint32_t(b.getInt("from", 0)), uint32_t(b.getInt("until", 0))});
    }
    auto out = buildingModuleSandboxJson(runBuildingModuleSandbox(o));
    out.set("style", Json::string(style));
    out.set("ticks", Json::number(int64_t(o.ticks)));
    out.set("tickRate", Json::number(int64_t(o.tickRate)));
    return out;
}

} // namespace

void registerBuildingModuleOps(Workspace& ws) {
    Workspace* w = &ws;
    ws.registerOp({
        "building_module_simulate",
        "Run the real building runtime (Simulation + BuildingWorldRuntime + SpatialWorld + regional nav) headless "
        "for a style and functional recipe, applying a script of open/close/toggle commands with per-command speed "
        "(permille of travel per fixed tick, or durationMs) to doors, gates, operable windows and the sliding roof. "
        "Returns ECS module states per sampled tick, collision passability, native nav reachability through "
        "entrances, transition events (started/opened/closed/stalled/reversed) and rerun + snapshot-restore checksum "
        "parity. Optional blockers place a body in an aperture to test obstruction. Writes nothing.",
        Json::parse(R"({
            "type": "object",
            "properties": {
                "style": {"type": "string"},
                "recipeFile": {"type": "string"},
                "recipe": {"type": "object"},
                "ticks": {"type": "integer", "minimum": 1, "maximum": 4000},
                "tickRate": {"type": "integer", "minimum": 1, "maximum": 240},
                "defaultSpeed": {"type": "integer", "minimum": 1, "maximum": 250},
                "sampleEvery": {"type": "integer", "minimum": 1, "maximum": 4000},
                "verifyReplay": {"type": "boolean"},
                "script": {"type": "array", "maxItems": 512, "items": {"type": "object", "properties": {
                    "tick": {"type": "integer", "minimum": 0},
                    "socket": {"type": "string"},
                    "action": {"enum": ["open", "close", "toggle"]},
                    "speed": {"type": "integer", "minimum": 0, "maximum": 250},
                    "durationMs": {"type": "integer", "minimum": 0, "maximum": 600000}
                }, "required": ["tick", "socket", "action"], "additionalProperties": false}},
                "blockers": {"type": "array", "maxItems": 16, "items": {"type": "object", "properties": {
                    "socket": {"type": "string"},
                    "from": {"type": "integer", "minimum": 0},
                    "until": {"type": "integer", "minimum": 0}
                }, "required": ["socket", "from", "until"], "additionalProperties": false}}
            },
            "required": ["style"],
            "additionalProperties": false
        })"),
        [w](const Json& p) { return simulate(*w, p); }
    });
    ws.registerOp({
        "building_module_list",
        "Read live functional module states (door/gate/window/roof position, motion, speed, traversability) and the "
        "current tick's transition events of a running building scene, from the play session's 'building.modules' "
        "channel. Imported scenes include authoredLift: committed phase, floor, queue, occupancy and node poses. "
        "No authored poses are returned during recovery or pending graph ACK. Returns available=false when no "
        "runtime is attached. Read-only.",
        Json::parse(R"({"type":"object","properties":{"sceneId":{"type":"string","pattern":"^[1-9][0-9]{0,18}$"}},"required":["sceneId"],"additionalProperties":false})"),
        [w](const Json& p) {
            const uint64_t id = parseSceneId(p.getStr("sceneId"));
            Json out = Json::object();
            if (!w->buildingModuleProvider) {
                out.set("available", Json::fromBool(false));
                out.set("reason", Json::string("No running building runtime attached"));
                return out;
            }
            const auto snapshot = w->buildingModuleProvider(id);
            out.set("available", Json::fromBool(snapshot.isObject()));
            if (snapshot.isObject()) out.set("snapshot", snapshot);
            else out.set("reason", Json::string("Building scene module state unavailable"));
            return out;
        }
    });
}

} // namespace aiverse::editor
