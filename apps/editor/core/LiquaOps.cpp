// LIQUA volumetric liquids (engine/fluid, docs/liqua.md) for agents and Studio: the open map's "liqua" section
// (volumes of water, oil, honey, mud, lava with fills, emitters, drains and NEREID hand-over), validated by the
// engine's own parser, undoable through the map history, and a deterministic headless preview.
#include "Workspace.h"
#include "engine/fluid/LiquaData.h"
#include <stdexcept>

namespace aiverse::editor {
namespace {
using namespace aiverse::fluid;

Json okJson() { Json r = Json::object(); r.set("ok", Json::fromBool(true)); return r; }

std::vector<LiquaVolumeDesc> mapVolumes(const Workspace& ws) {
    std::vector<LiquaVolumeDesc> vols;
    std::string err;
    if (!liquaParseSection(ws.map.data.extra["liqua"], vols, err)) throw std::runtime_error("map liqua section: " + err);
    return vols;
}

void storeVolumes(Workspace& ws, const std::vector<LiquaVolumeDesc>& vols) {
    ws.map.beginEdit();
    if (vols.empty()) {
        ws.map.data.extra.erase("liqua");
    } else {
        Json list = Json::array();
        for (const auto& v : vols) list.push(liquaVolumeJson(v));
        Json section = Json::object();
        section.set("volumes", std::move(list));
        ws.map.data.extra.set("liqua", std::move(section));
    }
    ws.map.touched();
}

Json vec(double x, double y, double z) {
    Json a = Json::array();
    a.push(Json::number(x, 4)); a.push(Json::number(y, 4)); a.push(Json::number(z, 4));
    return a;
}

Json summary(const LiquaVolumeDesc& d) {
    Json j = Json::object();
    j.set("id", Json::string(d.id));
    Json mats = Json::array();
    for (uint32_t i = 0; i < d.materialCount; ++i) mats.push(Json::string(d.presets[i].empty() ? "water" : d.presets[i]));
    j.set("materials", std::move(mats));
    const auto& p = d.params;
    j.set("lo", vec(p.boxLo.x.toDouble(), p.boxLo.y.toDouble(), p.boxLo.z.toDouble()));
    j.set("hi", vec(p.boxHi.x.toDouble(), p.boxHi.y.toDouble(), p.boxHi.z.toDouble()));
    j.set("fills", Json::number(int64_t(d.fills.size())));
    j.set("emitters", Json::number(int64_t(d.emitters.size())));
    j.set("drains", Json::number(int64_t(d.drains.size())));
    j.set("nereid", Json::fromBool(d.nereid));
    j.set("terrain", Json::fromBool(d.terrain));
    j.set("walls", Json::fromBool(d.renderWalls));
    j.set("bounds", Json::string(p.open ? "open" : "box"));
    if (p.open && d.limitAuthored) {
        j.set("limitLo", vec(p.limitLo.x.toDouble(), p.limitLo.y.toDouble(), p.limitLo.z.toDouble()));
        j.set("limitHi", vec(p.limitHi.x.toDouble(), p.limitHi.y.toDouble(), p.limitHi.z.toDouble()));
    }
    j.set("resolution", Json::string(d.renderResolution == 1 ? "full" : d.renderResolution == 2 ? "half" : "auto"));
    if (d.zone) {   // particles only around a point; "camera": view-only in the game
        Json z = Json::object();
        z.set("radius", Json::number(d.zoneDesc.radius.toDouble(), 4));
        z.set("depth", Json::number(d.zoneDesc.depth.toDouble(), 4));
        z.set("follow", Json::string(d.zoneCamera ? "camera" : "fixed"));
        if (d.zoneDesc.hasLevel) z.set("level", Json::number(d.zoneDesc.level.toDouble(), 4));
        j.set("zone", std::move(z));
    }
    LiquaVolume vol;
    if (liquaBuildVolume(d, vol)) j.set("particles", Json::number(int64_t(vol.solver.size())));
    return j;
}

const char* kVolumeSchema = R"({"type":"object","description":"A LIQUA volume as in the map's liqua.volumes (docs/liqua.md): id, box {lo,hi}, h, spacing, substeps, iterations, gravity, ambient, density, materials [{preset, overrides}], fills [{lo,hi,material,temperature}], emitters [{position,velocity,radius,material,temperature}], drains [{lo,hi}], nereid, terrain (the game map's ground is a boundary; ignored by the headless preview), bounds box|open (open: no container walls, the liquid flows over the whole map; box only anchors where fills and emitters start; neighbour search is hashed so the area is unbounded), limit {lo,hi} (open only: particles leaving it are removed; default the map's extents), zone {radius, depth, margin, center [x,z], level, follow fixed|camera} (open only: particles only in a cylinder around center or, in the game view, the camera; filled from the NEREID water there (the map's nereidWater surfaces) or from level; fills and emitters not allowed; camera zones are view-only and never touch the simulation), render {radius, resolution auto|full|half, walls (box only)}."})";
} // namespace

void registerLiquaOps(Workspace& ws) {
    ws.registerOp({"liqua_presets",
        "LIQUA liquid material presets (water, oil, honey, mud, lava) with their solver parameters (viscosity, cohesion, "
        "yield speed, temperature behaviour) and the fields a volume's materials[] entry may override.",
        Json::parse(R"({"type":"object","properties":{}})"),
        [](const Json&) {
            Json list = Json::array();
            for (uint32_t i = 0; i <= uint32_t(LiquaPreset::Lava); ++i) {
                const auto preset = LiquaPreset(i);
                const auto m = liquaPreset<Real>(preset);
                Json e = Json::object();
                e.set("preset", Json::string(liquaPresetName(preset)));
                e.set("viscosity", liquaRealJson(m.viscosity));
                e.set("viscosityCold", liquaRealJson(m.viscosityCold));
                e.set("hotTemp", liquaRealJson(m.hotTemp));
                e.set("coldTemp", liquaRealJson(m.coldTemp));
                e.set("cohesion", liquaRealJson(m.cohesion));
                e.set("coolRate", liquaRealJson(m.coolRate));
                e.set("diffusion", liquaRealJson(m.diffusion));
                e.set("solidTemp", liquaRealJson(m.solidTemp));
                e.set("yieldSpeed", liquaRealJson(m.yieldSpeed));
                e.set("solidifies", Json::fromBool(m.solidifies));
                list.push(std::move(e));
            }
            Json r = Json::object();
            r.set("presets", std::move(list));
            return r;
        }});

    ws.registerOp({"liqua_list",
        "Liquid volumes of the open map (its liqua section): id, materials, container box, counts of fills, emitters and "
        "drains, NEREID hand-over and the number of particles the fills create.",
        Json::parse(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) {
            Json list = Json::array();
            for (const auto& v : mapVolumes(ws)) list.push(summary(v));
            Json r = Json::object();
            r.set("volumes", std::move(list));
            return r;
        }});

    ws.registerOp({"liqua_get",
        "One liquid volume of the open map as full JSON (the format liqua_set takes).",
        Json::parse(R"({"type":"object","properties":{"id":{"type":"string"}},"required":["id"]})"),
        [&ws](const Json& p) {
            const std::string id = p.getStr("id");
            for (const auto& v : mapVolumes(ws)) if (v.id == id) return liquaVolumeJson(v);
            throw std::runtime_error("liqua_get: no volume '" + id + "'");
        }});

    ws.registerOp({"liqua_set",
        "Add or replace (by id) a liquid volume in the open map. The volume is validated by the engine parser; on any "
        "error nothing changes and the error names the field. Undoable. Example: {\"volume\":{\"id\":\"pool\",\"box\":{\"lo\":[0,0,0],"
        "\"hi\":[2,1,1]},\"materials\":[{\"preset\":\"water\"}],\"fills\":[{\"lo\":[0,0,0],\"hi\":[0.6,0.6,1]}]}}.",
        Json::parse(std::string(R"({"type":"object","properties":{"volume":)") + kVolumeSchema + R"(},"required":["volume"]})"),
        [&ws](const Json& p) {
            LiquaVolumeDesc d;
            std::string err;
            if (!liquaParseVolume(p["volume"], d, err)) throw std::runtime_error("liqua_set: " + err);
            LiquaVolume probe;
            if (!liquaBuildVolume(d, probe)) throw std::runtime_error("liqua_set: the solver refuses these parameters");
            auto vols = mapVolumes(ws);
            bool replaced = false;
            for (auto& v : vols) if (v.id == d.id) { v = d; replaced = true; }
            if (!replaced) {
                if (vols.size() >= kLiquaMaxVolumes) throw std::runtime_error("liqua_set: at most 32 volumes per map");
                vols.push_back(d);
            }
            storeVolumes(ws, vols);
            Json r = okJson();
            r.set("replaced", Json::fromBool(replaced));
            r.set("volume", summary(d));
            return r;
        }});

    ws.registerOp({"liqua_delete",
        "Remove a liquid volume from the open map by id. Undoable.",
        Json::parse(R"({"type":"object","properties":{"id":{"type":"string"}},"required":["id"]})"),
        [&ws](const Json& p) {
            const std::string id = p.getStr("id");
            auto vols = mapVolumes(ws);
            const size_t before = vols.size();
            std::erase_if(vols, [&](const LiquaVolumeDesc& v) { return v.id == id; });
            if (vols.size() == before) throw std::runtime_error("liqua_delete: no volume '" + id + "'");
            storeVolumes(ws, vols);
            return okJson();
        }});

    ws.registerOp({"liqua_preview",
        "Run one liquid volume headless for some seconds (default 1, at most 10; 60 ticks per second) with its emitters "
        "and drains, without touching the map or a running game. Reports particles, emitted, drained, frozen (solid "
        "lava), mean and max height, horizontal extent, max speed, mean temperature and a state hash (equal hashes = "
        "identical result in the deterministic numeric mode); lost = particles that left an open volume's limit; zoneSpawned / zoneReturned = a zone volume filled from its level / given back. Pass id (a map volume) or volume (unsaved JSON).",
        Json::parse(std::string(R"({"type":"object","properties":{"id":{"type":"string"},"volume":)") + kVolumeSchema +
                    R"(,"seconds":{"type":"number","minimum":0,"maximum":10}}})"),
        [&ws](const Json& p) {
            LiquaVolumeDesc d;
            std::string err;
            if (p.has("volume")) {
                if (!liquaParseVolume(p["volume"], d, err)) throw std::runtime_error("liqua_preview: " + err);
            } else {
                const std::string id = p.getStr("id");
                bool found = false;
                for (const auto& v : mapVolumes(ws)) if (v.id == id) { d = v; found = true; }
                if (!found) throw std::runtime_error("liqua_preview: no volume '" + id + "'");
            }
            const double seconds = p.has("seconds") ? p["seconds"].toDouble(1) : 1;
            if (!(seconds >= 0 && seconds <= 10)) throw std::runtime_error("liqua_preview: seconds 0..10");
            const auto st = liquaRun(d, int(seconds * 60 + 0.5));
            Json r = Json::object();
            r.set("id", Json::string(d.id));
            r.set("seconds", Json::number(seconds, 3));
            r.set("steps", Json::number(int64_t(st.steps)));
            r.set("particles", Json::number(int64_t(st.particles)));
            r.set("emitted", Json::number(int64_t(st.emitted)));
            r.set("drained", Json::number(int64_t(st.drained)));
            r.set("lost", Json::number(int64_t(st.lost)));
            if (d.zone) {   // headless: the zone's level is its water (no map NEREID bodies)
                r.set("zoneSpawned", Json::number(int64_t(st.zoneSpawned)));
                r.set("zoneReturned", Json::number(int64_t(st.zoneReturned)));
            }
            r.set("frozen", Json::number(int64_t(st.frozen)));
            r.set("meanY", Json::number(st.meanY, 4));
            r.set("maxY", Json::number(st.maxY, 4));
            Json ex = Json::array(); ex.push(Json::number(st.minX, 4)); ex.push(Json::number(st.maxX, 4)); r.set("extentX", std::move(ex));
            Json ez = Json::array(); ez.push(Json::number(st.minZ, 4)); ez.push(Json::number(st.maxZ, 4)); r.set("extentZ", std::move(ez));
            r.set("maxSpeed", Json::number(st.maxSpeed, 3));
            r.set("meanTemperature", Json::number(st.meanTemp, 1));
            r.set("hash", Json::string(std::to_string(st.hash)));
            return r;
        }});
}

} // namespace aiverse::editor
