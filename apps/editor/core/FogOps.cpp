#include "FogOps.h"
#include <stdexcept>
#include <string>
#include "../../../engine/view/FogStyle.h"

namespace aiverse::editor {

namespace {
// Keys of the "fogOfWar" block that belong to the game (simulation), not to the look: kept when a preset is applied.
constexpr const char* kGameKeys[] = {"mode", "shareAllies", "lineOfSight", "rockHeight", "ellipse", "memory", "show", "volume"};
void needProject(const Workspace& ws) { if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first"); }
bool knownPreset(const std::string& id) {
    for (const auto& p : view::kFogPresets) if (id == p.id) return true;
    return false;
}
} // namespace

void registerFogOps(Workspace& ws) {
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const char* schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    add("fog_presets",
        "Fog of war look presets (docs/fog-of-war.md): id, name, description, and the open project's current preset. "
        "Apply one with fog_preset; fine-tune any key with rules_merge {path: \"fogOfWar\"}.",
        "{}", [w](const Json&) {
            Json a = Json::array();
            for (const auto& p : view::kFogPresets) {
                Json o = Json::object();
                o.set("id", Json::string(p.id)); o.set("name", Json::string(p.name)); o.set("description", Json::string(p.description));
                a.push(o);
            }
            Json r = Json::object();
            r.set("presets", a);
            if (!w->project.dir.empty()) r.set("current", Json::string(w->project.rulesJson["fogOfWar"].getStr("preset", "classic")));
            return r;
        });
    add("fog_preset",
        "Apply a fog of war look preset to the open project (rules fogOfWar.preset): classic, memory, clouds, paper, "
        "tactical, pixel. Replaces the look keys of the block (colour, style, pattern, edge, memoryGrade, memoryLook ...) "
        "and keeps the game keys (mode, shareAllies, lineOfSight, rockHeight, ellipse, memory, show) and the 3D layer (volume). Undoable.",
        R"({"type":"object","required":["preset"],"properties":{"preset":{"type":"string","enum":["classic","memory","clouds","paper","tactical","pixel"]}}})",
        [w](const Json& p) {
            needProject(*w);
            const std::string id = p.getStr("preset");
            if (!knownPreset(id)) throw std::runtime_error("preset: classic, memory, clouds, paper, tactical or pixel");
            const Json& cur = w->project.rulesJson["fogOfWar"];
            Json next = Json::object();
            if (cur.isObject()) for (const char* k : kGameKeys) if (cur.has(k)) next.set(k, cur[k]);
            next.set("preset", Json::string(id));
            Json q = Json::object();
            q.set("path", Json::string("fogOfWar"));
            q.set("value", next);
            return w->call("rules_set", q);
        });
    add("fog_memory",
        "Fog memory of the open project (rules fogOfWar.memory, optional, off by default): each player keeps the last "
        "state it saw of other players' objects, sees it as ghosts on explored ground out of sight, and can order "
        "attacks on them (the units go to where it was seen). memory: none, structures, all (units too), units.",
        R"({"type":"object","required":["memory"],"properties":{"memory":{"type":"string","enum":["none","structures","all","units"]}}})",
        [w](const Json& p) {
            needProject(*w);
            const std::string m = p.getStr("memory");
            if (m != "none" && m != "structures" && m != "all" && m != "units") throw std::runtime_error("memory: none, structures, all or units");
            Json v = Json::object();
            v.set("memory", Json::string(m));
            Json q = Json::object();
            q.set("path", Json::string("fogOfWar"));
            q.set("value", v);
            return w->call("rules_merge", q);
        });
    add("fog_volume",
        "3D fog of war of the open project (rules fogOfWar.volume, optional, off by default): a volumetric cloud layer "
        "over the map shaped by the fog-of-war field (dense over never-seen ground, thin or clear over remembered, "
        "none in sight), drawn by PRISMA local fog on HDR frames; the flat look stays underneath and on weak GPUs. "
        "enabled turns it on or off; style: clouds (lit cloud bank, a wall at the sight edge) or shroud (low dark layer "
        "hugging the ground, darker memory, black unknown, drifting smoke on the sight edge: edge strength). Other keys "
        "(height, density, explored, color, scale, coverage, softness, wind, selfShadow, ambient, edge) are merged into "
        "the block. Undoable.",
        R"({"type":"object","required":["enabled"],"properties":{"enabled":{"type":"boolean"},"style":{"type":"string","enum":["clouds","shroud"]},"edge":{"type":"number"},"height":{"type":"number"},"density":{"type":"number"},"explored":{"type":"number"},"color":{"type":"array"},"scale":{"type":"number"},"coverage":{"type":"number"},"softness":{"type":"number"},"wind":{"type":"array"},"selfShadow":{"type":"number"},"ambient":{"type":"number"}}})",
        [w](const Json& p) {
            needProject(*w);
            if (p["enabled"].type() != Json::Type::Bool) throw std::runtime_error("enabled: true or false");
            Json vol = Json::object();
            for (const auto& [k, v] : p.members()) {
                if (k == "enabled") { vol.set(k, v); continue; }
                if (k == "style") {
                    if (v.str() != "clouds" && v.str() != "shroud") throw std::runtime_error("style: clouds or shroud");
                    vol.set(k, v); continue;
                }
                if (k == "color" || k == "wind") { if (!v.isArray()) throw std::runtime_error(k + ": array"); vol.set(k, v); continue; }
                static const char* nums[] = {"height", "density", "explored", "scale", "coverage", "softness", "selfShadow", "ambient", "edge"};
                bool known = false;
                for (const char* n : nums) if (k == n) known = true;
                if (!known) throw std::runtime_error("unknown key " + k);
                if (!v.isNumber()) throw std::runtime_error(k + ": number");
                vol.set(k, v);
            }
            Json v = Json::object();
            v.set("volume", vol);
            Json q = Json::object();
            q.set("path", Json::string("fogOfWar"));
            q.set("value", v);
            return w->call("rules_merge", q);
        });
}

} // namespace aiverse::editor
