#pragma once
#include <stdexcept>
// LIQUA scene data: the "liqua" section of a map / scene JSON, its validation, the round trip back to JSON (Studio,
// MCP) and spawning of the ECS entities (volume, emitters, drains, NEREID hand-over). Numbers are read from their
// JSON literals into Real (exact decimal parsing in the deterministic mode), never through a platform float.
//
//   "liqua": { "volumes": [ {
//       "id": "pool",                                  // unique, [A-Za-z0-9_-], up to 48 chars
//       "box": { "lo": [0,0,0], "hi": [1,1,0.5] },     // container, metres
//       "h": 0.1, "spacing": 0.5, "substeps": 2, "iterations": 3,
//       "gravity": [0,-9.81,0], "ambient": 20, "density": 1000,
//       "materials": [ { "preset": "water" }, { "preset": "lava", "coolRate": 0.3 } ],   // up to 8
//       "fills":    [ { "lo": [...], "hi": [...], "material": 0, "temperature": 20 } ],
//       "emitters": [ { "position": [...], "velocity": [...], "radius": 0.05, "material": 1, "temperature": 20 } ],
//       "drains":   [ { "lo": [...], "hi": [...] } ],
//       "nereid": true,                                // hand liquid over to NEREID water bodies
//       "terrain": true,                               // the map's ground is a boundary (game hosts, liquaHeightSdf)
//       "bounds": "open",                              // "box" (default): container walls; "open": no walls, the
//       "limit": { "lo": [...], "hi": [...] },         //   liquid flows anywhere inside the limit (default: the map)
//       "zone": { "radius": 4, "depth": 2, "margin": 0.5,  // open only: particles only in a cylinder (LiquaZone.h)
//                 "center": [x, z], "level": 1.2,      //   around center (or the camera: "follow": "camera"),
//                 "follow": "fixed" },                 //   filled from the NEREID water there (else from level)
//       "render":   { "radius": 0.03, "resolution": "auto", "walls": true }   // presentation only (LiquaRenderer)
//   } ] }
#include "LiquaEcs.h"
#include "LiquaFloodScene.h"
#include "LiquaNereid.h"
#include "LiquaZone.h"
#include "engine/data/Json.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <type_traits>
#include <vector>

namespace aiverse::fluid {

inline constexpr size_t kLiquaMaxVolumes = 32;
inline constexpr size_t kLiquaMaxItems = 64; // fills, emitters, drains per volume

struct LiquaFillDesc { Vec3 lo{}, hi{}; uint32_t material = 0; Real temperature = Real::fromInt(20); };
struct LiquaDrainDesc { Vec3 lo{}, hi{}; };

struct LiquaVolumeDesc {
    std::string id;
    LiquaParams params;
    std::array<std::string, kLiquaMaxMaterials> presets{}; // preset name per material slot ("" = custom/unused)
    uint32_t materialCount = 1;
    uint32_t substeps = 2;
    std::vector<LiquaFillDesc> fills;
    std::vector<BasicLiquaEmitter<Real>> emitters;
    std::vector<LiquaDrainDesc> drains;
    bool flip = false;      // pressure-grid family
    bool apic = false;      // affine transfer instead of FLIP
    bool nereid = false;
    std::optional<LiquaFloodScene> flood;
    bool terrain = false;    // the host turns its ground into `sdf` (liquaHeightSdf) before spawning
    BasicLiquaSdf<Real> sdf; // static geometry the liquid flows over (empty: none); not part of the JSON
    double renderRadius = 0; // metres; 0 = 0.6 * spacing * h
    uint8_t renderResolution = 0; // 0 auto, 1 full, 2 half (render.resolution "auto" | "full" | "half")
    bool renderMesh = false;
    bool renderWalls = false;     // render.walls: draw the container as glass walls
    bool limitAuthored = false;   // "limit" given (else the host sets params.limitLo/Hi, e.g. to the map)
    bool zone = false;            // "zone": particles only around a point (LiquaZone)
    bool zoneCamera = false;      // zone.follow "camera": view-only, the game view runs it around its camera
    LiquaZone zoneDesc;           // radius, depth, margin, center, level (the state fields stay default)
};

inline const char* liquaPresetName(LiquaPreset p) {
    switch (p) {
    case LiquaPreset::Water: return "water";
    case LiquaPreset::Oil: return "oil";
    case LiquaPreset::Honey: return "honey";
    case LiquaPreset::Mud: return "mud";
    case LiquaPreset::Lava: return "lava";
    }
    return "water";
}
inline bool liquaPresetFromName(const std::string& name, LiquaPreset& out) {
    for (uint32_t i = 0; i <= uint32_t(LiquaPreset::Lava); ++i)
        if (name == liquaPresetName(LiquaPreset(i))) { out = LiquaPreset(i); return true; }
    return false;
}

template <class R = Real>
inline R liquaJsonReal(const Json& j, R def) {
    if (!j.isNumber()) return def;
    if constexpr (std::is_same_v<R, Real>) return j.fx(def);
    else return R::fromDouble(j.toDouble(def.toDouble()));
}
template <class R = Real>
inline Json liquaRealJson(R v) {
    if constexpr (std::is_same_v<R, Real>) return Json::number(v);
    else return Json::number(v.toDouble(), 6);
}

namespace detail {
inline bool readVec(const Json& j, Vec3& out, const char* what, std::string& err) {
    if (!j.isArray() || j.size() != 3) { err = std::string(what) + ": expected [x, y, z]"; return false; }
    for (size_t i = 0; i < 3; ++i) if (!j[i].isNumber()) { err = std::string(what) + ": expected numbers"; return false; }
    out = {liquaJsonReal(j[0], Real{}), liquaJsonReal(j[1], Real{}), liquaJsonReal(j[2], Real{})};
    return true;
}
inline Json vecJson(const Vec3& v) {
    Json a = Json::array();
    a.push(liquaRealJson(v.x)); a.push(liquaRealJson(v.y)); a.push(liquaRealJson(v.z));
    return a;
}
inline bool validId(const std::string& id) {
    if (id.empty() || id.size() > 48) return false;
    for (char c : id) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    return true;
}
inline bool insideBox(const Vec3& p, const Vec3& lo, const Vec3& hi) {
    return !(p.x < lo.x || hi.x < p.x || p.y < lo.y || hi.y < p.y || p.z < lo.z || hi.z < p.z);
}
} // namespace detail

// Material fields that may override a preset (same names in JSON).
inline void liquaReadMaterial(const Json& j, BasicLiquaMaterial<Real>& m) {
    m.viscosity = liquaJsonReal(j["viscosity"], m.viscosity);
    m.viscosityCold = liquaJsonReal(j["viscosityCold"], m.viscosityCold);
    m.hotTemp = liquaJsonReal(j["hotTemp"], m.hotTemp);
    m.coldTemp = liquaJsonReal(j["coldTemp"], m.coldTemp);
    m.cohesion = liquaJsonReal(j["cohesion"], m.cohesion);
    m.coolRate = liquaJsonReal(j["coolRate"], m.coolRate);
    m.diffusion = liquaJsonReal(j["diffusion"], m.diffusion);
    m.solidTemp = liquaJsonReal(j["solidTemp"], m.solidTemp);
    m.yieldSpeed = liquaJsonReal(j["yieldSpeed"], m.yieldSpeed);
    if (j.has("solidifies")) m.solidifies = j["solidifies"].boolean(m.solidifies);
}

// Parses and validates one volume. On failure returns false with a message naming the field.
inline bool liquaParseVolume(const Json& j, LiquaVolumeDesc& d, std::string& err) {
    using detail::readVec;
    d = LiquaVolumeDesc{};
    if (!j.isObject()) { err = "volume: expected an object"; return false; }
    d.id = j["id"].str();
    if (!detail::validId(d.id)) { err = "id: 1-48 characters of A-Z a-z 0-9 _ -"; return false; }
    const auto solver = j.has("solver") ? j.getStr("solver") : "pbf";
    if (solver != "pbf" && solver != "flip" && solver != "apic") { err = "solver: pbf | flip | apic"; return false; }
    d.apic = solver == "apic";
    d.flip = d.apic || solver == "flip";
    auto& p = d.params;
    if (!readVec(j["box"]["lo"], p.boxLo, "box.lo", err) || !readVec(j["box"]["hi"], p.boxHi, "box.hi", err)) return false;
    p.h = liquaJsonReal(j["h"], p.h);
    p.spacing = liquaJsonReal(j["spacing"], p.spacing);
    if (j.has("gravity") && !readVec(j["gravity"], p.gravity, "gravity", err)) return false;
    p.iterations = int(j["iterations"].integer(p.iterations));
    p.ambientTemp = liquaJsonReal(j["ambient"], p.ambientTemp);
    p.density = liquaJsonReal(j["density"], p.density);
    const int64_t sub = j["substeps"].integer(2);
    if (sub < 1 || sub > 8) { err = "substeps: 1..8"; return false; }
    d.substeps = uint32_t(sub);
    const Json& mats = j["materials"];
    if (mats.isArray()) {
        if (mats.size() == 0 || mats.size() > kLiquaMaxMaterials) { err = "materials: 1..8 entries"; return false; }
        d.materialCount = uint32_t(mats.size());
        for (size_t i = 0; i < mats.size(); ++i) {
            LiquaPreset preset = LiquaPreset::Water;
            const std::string name = mats[i]["preset"].str("water");
            if (!liquaPresetFromName(name, preset)) { err = "materials[" + std::to_string(i) + "].preset: water | oil | honey | mud | lava"; return false; }
            d.presets[i] = name;
            p.materials[i] = liquaPreset<Real>(preset);
            liquaReadMaterial(mats[i], p.materials[i]);
        }
    } else {
        d.presets[0] = "water";
    }
    if (!validLiquaParams(p)) { err = "parameters out of range (box, h, spacing, iterations, materials)"; return false; }
    auto items = [&](const char* key) -> const Json& { return j[key]; };
    auto tooMany = [&](const char* key) {
        if (items(key).size() > kLiquaMaxItems) { err = std::string(key) + ": at most 64"; return true; }
        return false;
    };
    if (tooMany("fills") || tooMany("emitters") || tooMany("drains")) return false;
    for (size_t i = 0; i < items("fills").size(); ++i) {
        const Json& f = items("fills")[i];
        LiquaFillDesc fill;
        const std::string at = "fills[" + std::to_string(i) + "]";
        if (!readVec(f["lo"], fill.lo, (at + ".lo").c_str(), err) || !readVec(f["hi"], fill.hi, (at + ".hi").c_str(), err)) return false;
        fill.material = uint32_t(f["material"].integer(0));
        fill.temperature = liquaJsonReal(f["temperature"], p.ambientTemp);
        if (fill.material >= d.materialCount) { err = at + ".material: no such material"; return false; }
        if (!(fill.lo.x < fill.hi.x && fill.lo.y < fill.hi.y && fill.lo.z < fill.hi.z)) { err = at + ": lo must be below hi"; return false; }
        d.fills.push_back(fill);
    }
    for (size_t i = 0; i < items("emitters").size(); ++i) {
        const Json& e = items("emitters")[i];
        BasicLiquaEmitter<Real> em;
        const std::string at = "emitters[" + std::to_string(i) + "]";
        if (!readVec(e["position"], em.position, (at + ".position").c_str(), err) ||
            !readVec(e["velocity"], em.velocity, (at + ".velocity").c_str(), err)) return false;
        em.radius = liquaJsonReal(e["radius"], em.radius);
        em.material = uint32_t(e["material"].integer(0));
        em.temperature = liquaJsonReal(e["temperature"], p.ambientTemp);
        if (e.has("enabled")) em.enabled = e["enabled"].boolean(true);
        if (em.material >= d.materialCount) { err = at + ".material: no such material"; return false; }
        if (em.velocity.lengthSq() == Real{}) { err = at + ".velocity: must not be zero"; return false; }
        if (!(Real{} < em.radius)) { err = at + ".radius: must be positive"; return false; }
        if (!detail::insideBox(em.position, p.boxLo, p.boxHi)) { err = at + ".position: outside the box"; return false; }
        d.emitters.push_back(em);
    }
    for (size_t i = 0; i < items("drains").size(); ++i) {
        const Json& r = items("drains")[i];
        LiquaDrainDesc drain;
        const std::string at = "drains[" + std::to_string(i) + "]";
        if (!readVec(r["lo"], drain.lo, (at + ".lo").c_str(), err) || !readVec(r["hi"], drain.hi, (at + ".hi").c_str(), err)) return false;
        d.drains.push_back(drain);
    }
    d.nereid = j["nereid"].boolean(false);
    d.terrain = j["terrain"].boolean(false);
    d.renderRadius = j["render"]["radius"].toDouble(0);
    if (d.renderRadius < 0 || d.renderRadius > 10) { err = "render.radius: 0..10 m"; return false; }
    const std::string res = j["render"]["resolution"].str("auto");
    if (res == "auto") d.renderResolution = 0;
    else if (res == "full") d.renderResolution = 1;
    else if (res == "half") d.renderResolution = 2;
    else { err = "render.resolution: auto, full or half"; return false; }
    d.renderWalls = j["render"]["walls"].boolean(false);
    const std::string bounds = j["bounds"].str("box");
    if (bounds != "box" && bounds != "open") { err = "bounds: box or open"; return false; }
    p.open = bounds == "open";
    if (j.has("limit")) {
        if (!p.open) { err = "limit: only with \"bounds\": \"open\""; return false; }
        if (!readVec(j["limit"]["lo"], p.limitLo, "limit.lo", err) || !readVec(j["limit"]["hi"], p.limitHi, "limit.hi", err)) return false;
        if (!(p.limitLo.x <= p.boxLo.x && p.limitLo.y <= p.boxLo.y && p.limitLo.z <= p.boxLo.z &&
              p.boxHi.x <= p.limitHi.x && p.boxHi.y <= p.limitHi.y && p.boxHi.z <= p.limitHi.z)) {
            err = "limit: must contain the box"; return false;
        }
        d.limitAuthored = true;
    }
    if (j.has("render") && !j["render"].isObject()) { err = "render: expected an object"; return false; }
    if (j["render"].has("surface")) {
        const auto surface = j["render"].getStr("surface");
        if (surface != "mesh" && surface != "splats") { err = "render.surface: mesh or splats"; return false; }
        d.renderMesh = surface == "mesh";
        if (d.renderMesh && (p.open || d.materialCount != 1 || d.presets[0] != "water")) {
            err = "render.surface: mesh requires a closed water tank";
            return false;
        }
    }
    if (p.open && d.renderWalls) { err = "render.walls: an open volume has no walls"; return false; }
    if (j.has("zone")) {
        const Json& z = j["zone"];
        if (!p.open) { err = "zone: only with \"bounds\": \"open\""; return false; }
        if (!z.isObject()) { err = "zone: expected an object"; return false; }
        auto& zd = d.zoneDesc;
        zd.radius = liquaJsonReal(z["radius"], zd.radius);
        zd.depth = liquaJsonReal(z["depth"], zd.depth);
        zd.margin = liquaJsonReal(z["margin"], zd.margin);
        if (!(p.h * Real::fromInt(2) < zd.radius) || Real::fromInt(1000) < zd.radius) { err = "zone.radius: 2 h .. 1000 m"; return false; }
        if (!(p.h < zd.depth) || Real::fromInt(100) < zd.depth) { err = "zone.depth: h .. 100 m"; return false; }
        if (zd.margin < Real{} || Real::fromInt(100) < zd.margin) { err = "zone.margin: 0 .. 100 m"; return false; }
        const Vec3 mid = (p.boxLo + p.boxHi) * Real::fromRatio(1, 2);
        zd.center = {mid.x, Real{}, mid.z};
        if (z.has("center")) {
            const Json& c = z["center"];
            if (!c.isArray() || c.size() != 2) { err = "zone.center: [x, z]"; return false; }
            zd.center = {liquaJsonReal(c[0], Real{}), Real{}, liquaJsonReal(c[1], Real{})};
        }
        if (z.has("level")) { zd.hasLevel = true; zd.level = liquaJsonReal(z["level"], Real{}); }
        const std::string follow = z["follow"].str("fixed");
        if (follow != "fixed" && follow != "camera") { err = "zone.follow: fixed or camera"; return false; }
        d.zoneCamera = follow == "camera";
        d.zone = true;
        if (!d.fills.empty() || !d.emitters.empty()) { err = "zone: a zone volume is filled from its water, no fills or emitters"; return false; }
    }
    if (j.has("flood")) {
        const auto spacing = p.spacing*p.h;
        if (d.nereid || p.open || d.materialCount!=1 || d.presets[0]!="water" ||
            spacing>Real::fromInt(1) || (spacing*Real::fromInt(1000)+Real::fromRatio(1,2)).toInt()<1) {
            err = "flood: use a closed water tank without static handover and 1..1000 mm rest spacing";
            return false;
        }
        try { d.flood = liquaParseFlood(j["flood"],p); }
        catch (const std::invalid_argument& e) { err = std::string("flood: ")+e.what(); return false; }
    }
    if (d.flip) {
        LiquaSolver check;
        FlipGrid grid;
        if (d.terrain || p.open || d.materialCount != 1 || d.presets[0] != "water" ||
            !flipWater(p.materials[0]) || !check.configure(p) || !flipGrid(check,grid)) {
            err = "solver: flip/apic needs one water material and a closed bounded box aligned to h";
            return false;
        }
    }
    return true;
}

inline Json liquaVolumeJson(const LiquaVolumeDesc& d) {
    using detail::vecJson;
    const auto& p = d.params;
    Json j = Json::object();
    j.set("id", Json::string(d.id));
    if (d.flip || d.apic) j.set("solver", Json::string(d.apic ? "apic" : "flip"));
    Json box = Json::object(); box.set("lo", vecJson(p.boxLo)); box.set("hi", vecJson(p.boxHi)); j.set("box", std::move(box));
    j.set("h", liquaRealJson(p.h));
    j.set("spacing", liquaRealJson(p.spacing));
    j.set("substeps", Json::number(int64_t(d.substeps)));
    j.set("iterations", Json::number(int64_t(p.iterations)));
    j.set("gravity", vecJson(p.gravity));
    j.set("ambient", liquaRealJson(p.ambientTemp));
    j.set("density", liquaRealJson(p.density));
    Json mats = Json::array();
    for (uint32_t i = 0; i < d.materialCount; ++i) {
        Json m = Json::object();
        const std::string name = d.presets[i].empty() ? "water" : d.presets[i];
        m.set("preset", Json::string(name));
        LiquaPreset preset = LiquaPreset::Water;
        liquaPresetFromName(name, preset);
        const auto base = liquaPreset<Real>(preset);
        const auto& cur = p.materials[i];
        auto diff = [&](const char* key, Real a, Real b) { if (!(a == b)) m.set(key, liquaRealJson(a)); };
        diff("viscosity", cur.viscosity, base.viscosity); diff("viscosityCold", cur.viscosityCold, base.viscosityCold);
        diff("hotTemp", cur.hotTemp, base.hotTemp); diff("coldTemp", cur.coldTemp, base.coldTemp);
        diff("cohesion", cur.cohesion, base.cohesion); diff("coolRate", cur.coolRate, base.coolRate);
        diff("diffusion", cur.diffusion, base.diffusion); diff("solidTemp", cur.solidTemp, base.solidTemp);
        diff("yieldSpeed", cur.yieldSpeed, base.yieldSpeed);
        if (cur.solidifies != base.solidifies) m.set("solidifies", Json::fromBool(cur.solidifies));
        mats.push(std::move(m));
    }
    j.set("materials", std::move(mats));
    Json fills = Json::array();
    for (const auto& f : d.fills) {
        Json o = Json::object(); o.set("lo", vecJson(f.lo)); o.set("hi", vecJson(f.hi));
        o.set("material", Json::number(int64_t(f.material))); o.set("temperature", liquaRealJson(f.temperature));
        fills.push(std::move(o));
    }
    j.set("fills", std::move(fills));
    Json ems = Json::array();
    for (const auto& e : d.emitters) {
        Json o = Json::object(); o.set("position", vecJson(e.position)); o.set("velocity", vecJson(e.velocity));
        o.set("radius", liquaRealJson(e.radius)); o.set("material", Json::number(int64_t(e.material)));
        o.set("temperature", liquaRealJson(e.temperature));
        if (!e.enabled) o.set("enabled", Json::fromBool(false));
        ems.push(std::move(o));
    }
    j.set("emitters", std::move(ems));
    Json drains = Json::array();
    for (const auto& r : d.drains) { Json o = Json::object(); o.set("lo", vecJson(r.lo)); o.set("hi", vecJson(r.hi)); drains.push(std::move(o)); }
    j.set("drains", std::move(drains));
    if (d.nereid) j.set("nereid", Json::fromBool(true));
    if (d.terrain) j.set("terrain", Json::fromBool(true));
    if (p.open) {
        j.set("bounds", Json::string("open"));
        if (d.limitAuthored) {
            Json l = Json::object(); l.set("lo", vecJson(p.limitLo)); l.set("hi", vecJson(p.limitHi)); j.set("limit", std::move(l));
        }
    }
    if (d.zone) {
        const auto& zd = d.zoneDesc;
        Json z = Json::object();
        z.set("radius", liquaRealJson(zd.radius)); z.set("depth", liquaRealJson(zd.depth)); z.set("margin", liquaRealJson(zd.margin));
        Json c = Json::array(); c.push(liquaRealJson(zd.center.x)); c.push(liquaRealJson(zd.center.z)); z.set("center", std::move(c));
        if (zd.hasLevel) z.set("level", liquaRealJson(zd.level));
        z.set("follow", Json::string(d.zoneCamera ? "camera" : "fixed"));
        j.set("zone", std::move(z));
    }
    if (d.flood) j.set("flood",liquaFloodJson(*d.flood));
    if (d.renderRadius > 0 || d.renderResolution || d.renderWalls || d.renderMesh) {
        Json r = Json::object();
        if (d.renderRadius > 0) r.set("radius", Json::number(d.renderRadius, 4));
        if (d.renderResolution) r.set("resolution", Json::string(d.renderResolution == 1 ? "full" : "half"));
        if (d.renderMesh) r.set("surface", Json::string("mesh"));
        if (d.renderWalls) r.set("walls", Json::fromBool(true));
        j.set("render", std::move(r));
    }
    return j;
}

inline bool liquaValidateVolumes(const std::vector<LiquaVolumeDesc>& volumes, std::string& err) {
    if (std::count_if(volumes.begin(), volumes.end(), [](const auto& v) { return v.flood.has_value(); }) > 1) {
        err = "flood: only one NEREID grid per world";
        return false;
    }
    if (std::count_if(volumes.begin(), volumes.end(), [](const auto& v) { return v.renderMesh; }) > 1) {
        err = "render.surface: select mesh on at most one tank per map";
        return false;
    }
    return true;
}

// Parses a whole "liqua" section (null or missing = no volumes). Rejects duplicate ids.
inline bool liquaParseSection(const Json& section, std::vector<LiquaVolumeDesc>& out, std::string& err) {
    out.clear();
    if (section.isNull()) return true;
    const Json& vols = section["volumes"];
    if (!section.isObject() || (!vols.isNull() && !vols.isArray())) { err = "liqua: expected { \"volumes\": [...] }"; return false; }
    if (vols.size() > kLiquaMaxVolumes) { err = "liqua.volumes: at most 32"; return false; }
    for (size_t i = 0; i < vols.size(); ++i) {
        LiquaVolumeDesc d;
        std::string e;
        if (!liquaParseVolume(vols[i], d, e)) { err = "liqua.volumes[" + std::to_string(i) + "]: " + e; return false; }
        for (const auto& o : out) if (o.id == d.id) { err = "liqua.volumes[" + std::to_string(i) + "]: duplicate id " + d.id; return false; }
        out.push_back(std::move(d));
    }
    return liquaValidateVolumes(out, err);
}

// "bounds": "open" without an authored "limit": the map's extents (its "size" in metres), 16 m below the box and
// 64 m above it. Game hosts call it before liquaHeightSdf.
inline void liquaDefaultLimit(LiquaVolumeDesc& d, const Json& map) {
    auto& p = d.params;
    if (!p.open || d.limitAuthored) return;
    const Json& sz = map["size"];
    const Real mw = sz.isArray() ? Real::fromInt(sz[0].integer(0)) : Real{}, mh = sz.isArray() ? Real::fromInt(sz[1].integer(0)) : Real{};
    p.limitLo = {std::min(Real{}, p.boxLo.x), p.boxLo.y - Real::fromInt(16), std::min(Real{}, p.boxLo.z)};
    p.limitHi = {std::max(mw, p.boxHi.x), p.boxHi.y + Real::fromInt(64), std::max(mh, p.boxHi.z)};
}

// Builds the solver of a volume (configured, filled). False when the solver refuses the parameters.
inline bool liquaBuildVolume(const LiquaVolumeDesc& d, LiquaVolume& vol) {
    vol = LiquaVolume{};
    vol.substeps = d.substeps;
    vol.flip = d.flip || d.apic;
    vol.solver.setApic(d.apic);
    if (!vol.solver.configure(d.params) || !vol.solver.setSdf(d.sdf)) return false;
    for (const auto& f : d.fills) vol.solver.fillBox(f.lo, f.hi, f.material, f.temperature);
    if (!d.sdf.values.empty()) {   // fills stop at the static geometry: no particle starts inside the ground
        auto& s = vol.solver;
        const Real invH = Real::fromInt(1) / d.params.h;
        s.drainIf([&](const Vec3& w) {
            Real dist;
            Vec3 n;
            return s.sampleSdf((w - d.params.boxLo) * invH, dist, n) && dist < s.params().particleRadius;
        });
    }
    if (vol.flip) {
        FlipGrid grid;
        return !d.terrain && d.materialCount == 1 && flipWater(d.params.materials[0]) && flipGrid(vol.solver,grid);
    }
    return true;
}

// Ground under a volume as its static boundary: samples height(x, z) (world metres, Real) on a grid of h/2 over
// the container (coarser when the grid would pass 1M samples) and stores the distance to the ground along its
// normal, (y - ground) / sqrt(1 + |grad ground|^2): positive above, negative below. Empty when the ground stays
// below the container (nothing to collide with). Deterministic for a deterministic height function.
// Open volumes (params.open): the grid covers the limit's x/z instead of the box, and in y the box top down to
// 1 m below the lowest ground there, so the liquid finds the ground wherever it flows.
template <class HeightFn>
inline BasicLiquaSdf<Real> liquaHeightSdf(const LiquaParams& p, HeightFn&& height) {
    BasicLiquaSdf<Real> g;
    Vec3 lo = p.boxLo, hi = p.boxHi;
    if (p.open) {
        lo.x = p.limitLo.x; lo.z = p.limitLo.z; hi.x = p.limitHi.x; hi.z = p.limitHi.z;
        // lowest ground on a coarse pass (1 m) sets the floor of the grid
        Real low = lo.y;
        for (Real z = lo.z; z <= hi.z; z = z + Real::fromInt(1))
            for (Real x = lo.x; x <= hi.x; x = x + Real::fromInt(1)) { const Real hc = height(x, z); if (hc < low) low = hc; }
        lo.y = std::max(low - Real::fromInt(1), p.limitLo.y);
    }
    const Vec3 size = hi - lo;
    Real cell = p.h / Real::fromInt(2);
    auto count = [&](Real len) { return uint32_t((len / cell).floorInt()) + 2u; };
    while (uint64_t(count(size.x)) * count(size.y) * count(size.z) > (uint64_t(1) << 20)) cell = cell * Real::fromInt(2);
    g.dims = {std::max(count(size.x), 2u), std::max(count(size.y), 2u), std::max(count(size.z), 2u)};
    g.origin = lo;
    g.cell = cell;
    const uint32_t nx = g.dims[0], ny = g.dims[1], nz = g.dims[2];
    std::vector<Real> ground(size_t(nx) * nz), slope(size_t(nx) * nz);
    Real top = Real::fromInt(-1000000);
    for (uint32_t z = 0; z < nz; ++z)
        for (uint32_t x = 0; x < nx; ++x) {
            const Real wx = lo.x + cell * Real::fromInt(x), wz = lo.z + cell * Real::fromInt(z);
            const Real hc = height(wx, wz);
            const Real gx = (height(wx + cell, wz) - height(wx - cell, wz)) / (cell * Real::fromInt(2));
            const Real gz = (height(wx, wz + cell) - height(wx, wz - cell)) / (cell * Real::fromInt(2));
            ground[x + size_t(nx) * z] = hc;
            slope[x + size_t(nx) * z] = Real::fromInt(1) / fxSqrt(Real::fromInt(1) + gx * gx + gz * gz);
            if (top < hc) top = hc;
        }
    if (top < lo.y) return {};
    g.values.resize(size_t(nx) * ny * nz);
    for (uint32_t z = 0; z < nz; ++z)
        for (uint32_t y = 0; y < ny; ++y)
            for (uint32_t x = 0; x < nx; ++x) {
                const size_t c = x + size_t(nx) * z;
                const Real wy = lo.y + cell * Real::fromInt(y);
                g.values[x + size_t(nx) * (y + size_t(ny) * z)] = (wy - ground[c]) * slope[c];
            }
    return g;
}

struct LiquaSpawned { Entity volume = kNullEntity; std::vector<Entity> links; };

// Creates the volume entity and its emitter / drain / NEREID link entities. The NEREID link needs
// installNereidHandover in setup; without it the link component cannot be added and nereid is ignored. A zone
// (not "follow": "camera") gets a LiquaZone on the volume entity: installZones in setup.
// A flood volume requires a resolved live NEREID body and a free flood resource.
inline LiquaSpawned liquaSpawn(World& world, const LiquaVolumeDesc& d, bool nereidInstalled,
                               Entity floodBody = kNullEntity) {
    LiquaSpawned s;
    if (d.flood) {
        const auto* body = world.alive(floodBody) ? world.tryGetConst<lib::nereid::WaterBodyComponent>(floodBody) : nullptr;
        if (!body || !lib::nereid::validWaterBody(*body) || world.resourceConst<lib::nereid::WaterFloodResource>())
            return s;
    }
    LiquaVolume vol;
    if (!liquaBuildVolume(d, vol)) return s;
    s.volume = world.create();
    world.add<LiquaVolume>(s.volume, std::move(vol));
    LiquaLook look;
    for (uint32_t i = 0; i < d.materialCount && i < kLiquaMaxMaterials; ++i) {
        LiquaPreset p;
        if (liquaPresetFromName(d.presets[i], p)) look.presets[i] = uint8_t(p);
    }
    look.radiusMm = uint32_t(d.renderRadius * 1000.0 + 0.5);
    look.resolution = d.renderResolution;
    look.mesh = d.renderMesh;
    look.walls = d.renderWalls ? 1 : 0;
    world.add<LiquaLook>(s.volume, look);
    if (d.zone) {
        LiquaZone z = d.zoneDesc;
        z.volume = s.volume;
        world.add<LiquaZone>(s.volume, z);
    }
    for (const auto& e : d.emitters) {
        Entity le = world.create();
        LiquaEmitterLink link; link.volume = s.volume; link.emitter = e;
        world.add<LiquaEmitterLink>(le, link);
        s.links.push_back(le);
    }
    for (const auto& r : d.drains) {
        Entity le = world.create();
        LiquaDrainLink link; link.volume = s.volume; link.lo = r.lo; link.hi = r.hi;
        world.add<LiquaDrainLink>(le, link);
        s.links.push_back(le);
    }
    if (d.flood) {
        world.setResource<lib::nereid::WaterFloodResource>(d.flood->bind(floodBody));
        for (auto link : d.flood->links) {
            link.volume = s.volume;
            const auto entity = world.create();
            world.add<LiquaFloodLink>(entity,link);
            s.links.push_back(entity);
        }
    }
    if (d.nereid && nereidInstalled) {
        Entity le = world.create();
        LiquaNereidLink link; link.volume = s.volume;
        world.add<LiquaNereidLink>(le, link);
        s.links.push_back(le);
    }
    return s;
}

// Headless preview of one volume (Studio / MCP "simulate"): runs ticks with its emitters and drains and reports
// what happened. Deterministic in the deterministic mode (same desc, same ticks -> same hash).
struct LiquaRunStats {
    uint32_t particles = 0, emitted = 0, drained = 0, frozen = 0, lost = 0;   // lost: left an open volume's limit
    uint32_t zoneSpawned = 0, zoneReturned = 0;   // particle zone: filled from its water / given back
    double meanY = 0, maxY = 0, maxSpeed = 0, minX = 0, maxX = 0, minZ = 0, maxZ = 0, meanTemp = 0;
    uint64_t steps = 0, hash = 0;
};
template<class Step> inline LiquaRunStats liquaRunWith(const LiquaVolumeDesc& d, int ticks, Step step,
    const std::function<void(LiquaSolver&,uint32_t)>& afterTick = {}) {
    if (d.flood && !afterTick) throw std::invalid_argument("flood: preview requires a bound NEREID grid");
    LiquaRunStats st;
    LiquaVolume vol;
    if (!liquaBuildVolume(d, vol)) return st;
    std::vector<BasicLiquaEmitter<Real>> emitters = d.emitters;
    LiquaZone zone = d.zoneDesc;   // headless: no NEREID bodies, the zone's level is its water
    auto zoneTick = [&] {
        if (!d.zone) return;
        const auto r = liquaZoneUpdate(vol.solver, zone, zone.center, liquaZoneWater(nullptr, zone, zone.center));
        st.zoneSpawned += r.spawned; st.zoneReturned += r.returned;
    };
    zoneTick();
    for (int t = 0; t < ticks; ++t) {   // same order as stepVolumes: substeps, then the drains once per tick
        for (uint32_t s = 0; s < vol.substeps; ++s) {
            for (auto& e : emitters) st.emitted += vol.solver.emit(e);
            step(vol.solver);
            ++st.steps;
        }
        for (const auto& r : d.drains) st.drained += vol.solver.drainBox(r.lo, r.hi);
        st.lost += vol.solver.removeOutsideLimit();
        zoneTick();
        if (afterTick) afterTick(vol.solver,uint32_t(t));
    }
    const auto& sv = vol.solver;
    st.particles = uint32_t(sv.size());
    st.minX = st.minZ = 1e30; st.maxX = st.maxZ = st.maxY = -1e30;
    const double h = sv.params().h.toDouble();
    for (size_t i = 0; i < sv.size(); ++i) {
        const auto w = sv.worldPosition(i);
        const double x = w.x.toDouble(), y = w.y.toDouble(), z = w.z.toDouble();
        st.meanY += y; st.maxY = std::max(st.maxY, y);
        st.minX = std::min(st.minX, x); st.maxX = std::max(st.maxX, x);
        st.minZ = std::min(st.minZ, z); st.maxZ = std::max(st.maxZ, z);
        const auto& v = sv.velocities()[i];
        st.maxSpeed = std::max(st.maxSpeed, std::sqrt(v.lengthSq().toDouble()) * h);
        st.meanTemp += sv.temperatures()[i].toDouble();
        if (sv.frozen(i)) ++st.frozen;
    }
    if (st.particles) { st.meanY /= st.particles; st.meanTemp /= st.particles; }
    else st.minX = st.maxX = st.minZ = st.maxZ = st.maxY = 0;
    st.hash = sv.hash();
    return st;
}

inline LiquaRunStats liquaRun(const LiquaVolumeDesc& d, int ticks) {
    if (!d.flip && !d.apic) return liquaRunWith(d,ticks,[](LiquaSolver& s){ s.step(); });
    FlipWork<Real> work;
    return liquaRunWith(d,ticks,[&](LiquaSolver& s) {
        if (!flipStep(s,work)) throw std::runtime_error("FLIP refused the preview batch");
    });
}

} // namespace aiverse::fluid
