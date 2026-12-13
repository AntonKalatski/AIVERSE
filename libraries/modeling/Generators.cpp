// Modeling library: parametric object generators (docs/modeling.md, "Generators"; header Generators.h). Curved
// parts reuse the M9 curves (sampleCurve, sweep): fences along a curve, the spiral stair handrail.
//
// Each generator writes a handful of nodes whose geometry is a list of elements (boxes, skeleton tubes, foliage
// cards), plus ordinary cone / sphere / volumeCsg nodes where those fit better (conifer tiers, low-poly canopies,
// rocks). Randomness comes only from a SplitMix64 stream seeded by the generator seed, so a document is reproducible
// on every machine; parameters not given are drawn from their variation range.
//
// GPU-TWIN: exempt — layout here is control code (a few hundred elements decided by branching rules); the bulk
// meshing of the emitted elements has its twin in GpuGenerators.h (modeling.generator_mesh), rocks reuse the
// modeling.sdf_field / modeling.volume_mesh twins and conifer / canopy roughness the modeling.mesh_displace twin.
#include <aiverselib/modeling/Generators.h>
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace aiverse::modeling {
namespace {
constexpr float kPi = 3.14159265358979323846f;
using render::float3;

// ---- deterministic randomness
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float unit() { return float(next() >> 40) * (1.0f / 16777216.0f); }   // [0, 1), exact
    float range(float a, float b) { return a + (b - a) * unit(); }
    int integer(int a, int b) { return b <= a ? a : a + int(next() % uint64_t(b - a + 1)); }   // [a, b]
    bool chance(float p) { return unit() < p; }
};
uint64_t mixSeed(uint64_t seed, uint64_t salt) {
    Rng r(seed ^ (salt * 0xD6E8FEB86659FD93ull));
    return r.next();
}

// ---- parameter specifications
struct Param {
    const char* name;
    float def, lo, hi, varyLo, varyHi;   // varyLo > varyHi: not varied
    bool integer;
    const char* description;
};
struct Kind {
    const char* id;
    const char* description;
    const char* styles;   // comma separated, index = style parameter
    std::vector<Param> params;
};
constexpr float N = 1, F = 0;   // vary off marker helpers
const std::vector<Kind>& kinds() {
    static const std::vector<Kind> k = {
        {"building", "multi-storey house shell: walls with window and door openings, floor bands, roof", "flat,gable,hip,shed",
         {{"width", 9, 3, 40, 6, 14, false, "footprint along X, m"},
          {"depth", 7, 3, 40, 5, 10, false, "footprint along Z, m"},
          {"floors", 2, 1, 12, 1, 4, true, "storeys"},
          {"floorHeight", 3, 2.4f, 6, 2.8f, 3.4f, false, "storey height, m"},
          {"style", 1, 0, 3, 0, 3, true, "roof: 0 flat, 1 gable, 2 hip, 3 shed"},
          {"roofPitch", 0.6f, 0.1f, 1.5f, 0.35f, 0.9f, false, "roof rise per metre of half depth"},
          {"overhang", 0.35f, 0, 1.5f, 0.15f, 0.6f, false, "roof overhang, m"},
          {"windowSpacing", 2.4f, 1.2f, 6, 1.9f, 3.2f, false, "distance between window centres, m"},
          {"windowWidth", 1.1f, 0.4f, 3, 0.8f, 1.4f, false, "m"},
          {"windowHeight", 1.4f, 0.4f, 3, 1.1f, 1.7f, false, "m"},
          {"wallThickness", 0.3f, 0.1f, 1, F, -N, false, "m"},
          {"plinth", 0.45f, 0, 2, 0.2f, 0.8f, false, "base height, m"},
          {"chimney", 0.5f, 0, 1, F, -N, false, "probability of a chimney on pitched roofs"}}},
        {"room", "interior room: floor, walls with a door and windows, optional ceiling and skirting", "",
         {{"width", 4, 1.5f, 30, 3, 6, false, "inner size along X, m"},
          {"depth", 5, 1.5f, 30, 3, 7, false, "inner size along Z, m"},
          {"height", 2.7f, 2, 8, 2.5f, 3.2f, false, "m"},
          {"wallThickness", 0.15f, 0.05f, 1, F, -N, false, "m"},
          {"doors", 1, 0, 4, F, -N, true, "door openings"},
          {"windows", 2, 0, 12, 0, 4, true, "window openings"},
          {"ceiling", 1, 0, 1, F, -N, true, "1 adds a ceiling slab"},
          {"skirting", 1, 0, 1, F, -N, true, "1 adds skirting boards"}}},
        {"stairs", "staircase: straight, L, U or spiral, with optional stringers and railings; starts at the origin",
         "straight,L,U,spiral",
         {{"height", 3, 0.3f, 20, 2.6f, 3.6f, false, "total rise, m"},
          {"width", 1.1f, 0.5f, 5, 0.9f, 1.5f, false, "m"},
          {"rise", 0.18f, 0.1f, 0.3f, 0.16f, 0.2f, false, "target step rise, m"},
          {"run", 0.28f, 0.15f, 0.6f, 0.25f, 0.32f, false, "step depth, m"},
          {"style", 0, 0, 3, 0, 3, true, "0 straight, 1 L, 2 U, 3 spiral"},
          {"solid", 0, 0, 1, 0, 1, true, "1 solid blocks, 0 treads on stringers"},
          {"railing", 1, 0, 2, 0, 2, true, "railings on 0, 1 or 2 sides"}}},
        {"fence", "fence along a path (generator key path [[x,z],...] or a straight length along X)", "picket,rail,panel,wall",
         {{"length", 8, 0.5f, 200, 5, 12, false, "straight length when there is no path, m"},
          {"height", 1.1f, 0.3f, 4, 0.8f, 1.6f, false, "m"},
          {"postSpacing", 2, 0.5f, 6, 1.6f, 2.6f, false, "m"},
          {"style", 0, 0, 3, 0, 3, true, "0 picket, 1 rail, 2 panel, 3 stone wall"},
          {"wear", 0.1f, 0, 0.6f, 0, 0.25f, false, "missing boards and lean, 0..1"}}},
        {"tree", "tree: tapered branch skeleton and leaf clusters, conifer tiers or a low-poly canopy",
         "broadleaf,conifer,lowpoly,bare",
         {{"height", 7, 1, 40, 4.5f, 11, false, "m"},
          {"style", 0, 0, 3, 0, 2, true, "0 broadleaf, 1 conifer, 2 low-poly, 3 bare"},
          {"trunkRadius", 0.25f, 0.03f, 2, 0.16f, 0.34f, false, "m"},
          {"levels", 3, 1, 4, 2, 3, true, "branching levels"},
          {"branches", 5, 2, 8, 3, 6, true, "children per branch"},
          {"spread", 0.75f, 0.2f, 1.4f, 0.5f, 1.0f, false, "branch angle, radians"},
          {"gnarl", 0.25f, 0, 1, 0.1f, 0.45f, false, "random bending"},
          {"leafSize", 0.7f, 0.1f, 3, 0.5f, 1.0f, false, "leaf card size, m"},
          {"leafDensity", 1, 0, 3, 0.7f, 1.4f, false, "leaf clusters multiplier"}}},
        {"bush", "bush: stems and a dome of leaf clusters or low-poly blobs", "leafy,lowpoly",
         {{"radius", 0.8f, 0.1f, 5, 0.5f, 1.2f, false, "m"},
          {"height", 1, 0.1f, 5, 0.6f, 1.4f, false, "m"},
          {"style", 0, 0, 1, 0, 1, true, "0 leafy, 1 low-poly"},
          {"leafSize", 0.35f, 0.05f, 2, 0.25f, 0.5f, false, "m"},
          {"density", 1, 0.2f, 3, 0.7f, 1.4f, false, "clusters multiplier"}}},
        {"rock", "rock from a signed distance volume: lumps, planar facets and noise; flat bottom on y = 0",
         "boulder,slab,spire,cluster",
         {{"size", 1, 0.05f, 30, 0.6f, 1.8f, false, "approximate width, m"},
          {"style", 0, 0, 3, 0, 3, true, "0 boulder, 1 slab, 2 spire, 3 cluster"},
          {"roughness", 0.06f, 0, 0.3f, 0.03f, 0.1f, false, "noise amplitude relative to size"},
          {"facets", 4, 0, 8, 2, 6, true, "planar cuts"},
          {"lumps", 2, 0, 6, 1, 4, true, "extra smooth lumps"},
          {"resolution", 28, 8, 64, F, -N, true, "volume cells per axis"}}},
    };
    return k;
}
const Kind& findKind(const std::string& id) {
    for (auto& k : kinds())
        if (id == k.id) return k;
    require(false, "unknown generator '" + id + "' (building, room, stairs, fence, tree, bush, rock)");
    return kinds()[0];
}

using Values = std::map<std::string, float>;
Values resolve(const Kind& kind, const Json& given, Rng& rng, bool vary) {
    require(given.isNull() || given.isObject(), "generator parameters must be an object");
    for (auto& [k, v] : given.members()) {
        bool known = false;
        for (auto& p : kind.params) known = known || k == p.name;
        require(known, std::string("generator '") + kind.id + "' has no parameter '" + k + "'");
    }
    Values out;
    for (auto& p : kind.params) {
        // Draw for every parameter, used or not, so adding a parameter value never shifts the others' draws.
        const float draw = rng.unit();
        float v = p.def;
        if (given.has(p.name)) v = number(given[p.name], p.def, p.name);
        else if (vary && p.varyLo <= p.varyHi) v = p.integer ? std::floor(p.varyLo + (p.varyHi - p.varyLo + 1) * draw) : p.varyLo + (p.varyHi - p.varyLo) * draw;
        if (p.integer) v = std::round(v);
        require(v >= p.lo && v <= p.hi, std::string(kind.id) + " " + p.name + " outside [" + std::to_string(p.lo) + ", " + std::to_string(p.hi) + "]");
        out[p.name] = v;
    }
    return out;
}

// ---- output assembly
Json num(float v) { return Json::number(double(v), 5); }
Json vec(std::initializer_list<float> v) {
    auto a = Json::array();
    for (float f : v) a.push(num(f));
    return a;
}
struct Material {
    std::string name;
    float3 color;
    float roughness, metallic;
};
struct Out {
    std::vector<Material> materials;
    std::map<std::string, std::vector<GenBox>> boxes;     // role -> elements (role = node name = material name)
    std::map<std::string, std::vector<GenTube>> tubes;
    std::map<std::string, std::vector<GenCard>> cards;
    std::map<std::string, std::string> roleMaterial;
    std::vector<Json> nodes;                               // extra nodes (ids are local names)
    int sides = 7;
    void material(const std::string& n, float3 c, float rough = 0.8f, float metal = 0) {
        for (auto& m : materials)
            if (m.name == n) return;
        materials.push_back({n, c, rough, metal});
    }
    void box(const std::string& role, float3 c, float3 s, float3 r = {}, float tx = 1, float tz = 1, float shx = 0, float shz = 0) {
        if (s.x <= 1e-4f || s.y <= 1e-4f || s.z <= 1e-4f) return;
        boxes[role].push_back({c.x, c.y, c.z, s.x, s.y, s.z, r.x, r.y, r.z, tx, tz, shx, shz});
    }
    void tube(const std::string& role, float3 a, float3 b, float ra, float rb) {
        if (render::length(b - a) < 1e-4f) return;
        tubes[role].push_back({a.x, a.y, a.z, b.x, b.y, b.z, std::max(ra, 0.002f), std::max(rb, 0.002f)});
    }
    void card(const std::string& role, float3 c, float3 n, float size, float angle) {
        cards[role].push_back({c.x, c.y, c.z, n.x, n.y, n.z, size, angle});
    }
};
float3 jitterColor(Rng& r, float3 c, float amount) {
    const float k = 1 + r.range(-amount, amount);
    return {std::clamp(c.x * k * (1 + r.range(-amount, amount) * .5f), 0.f, 1.f), std::clamp(c.y * k, 0.f, 1.f),
            std::clamp(c.z * k * (1 + r.range(-amount, amount) * .5f), 0.f, 1.f)};
}
float3 pick(Rng& r, std::initializer_list<float3> palette) {
    const int i = r.integer(0, int(palette.size()) - 1);
    return *(palette.begin() + i);
}
// Rotation about Y by yaw, same convention as boxes (R = Rz Ry Rx with only Ry).
float3 yawPoint(float yaw, float3 p) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {c * p.x + s * p.z, p.y, c * p.z - s * p.x};
}

// ---- walls with openings (building, room)
struct Opening {
    float center, width, bottom, top;   // along the run; heights above the band base
    bool door;
};
// A wall run along local X (centre at 0, length L) at local z0, rotated by yaw about Y; band y0..y0+h.
void wallRun(Out& o, float yaw, float z0, float L, float t, float y0, float h, std::vector<Opening> openings,
             const std::string& wall, const std::string& glass, const std::string& trim, const std::string& door) {
    std::sort(openings.begin(), openings.end(), [](const Opening& a, const Opening& b) { return a.center < b.center; });
    auto put = [&](const std::string& role, float x0, float x1, float b, float top, float depth, float zoff) {
        if (x1 - x0 < 1e-3f || top - b < 1e-3f) return;
        o.box(role, yawPoint(yaw, {(x0 + x1) * .5f, y0 + (b + top) * .5f, z0 + zoff}), {x1 - x0, top - b, depth}, {0, yaw, 0});
    };
    float x = -L * .5f;
    for (auto& op : openings) {
        const float a = std::max(op.center - op.width * .5f, x), b = std::min(op.center + op.width * .5f, L * .5f);
        if (b <= a) continue;
        put(wall, x, a, 0, h, t, 0);
        put(wall, a, b, 0, op.bottom, t, 0);
        put(wall, a, b, op.top, h, t, 0);
        if (op.door) {
            put(door, a + .02f, b - .02f, op.bottom, op.top - .02f, t * .25f, -t * .2f);
        } else {
            put(glass, a, b, op.bottom, op.top, t * .2f, 0);
            put(trim, a - .05f, b + .05f, op.bottom - .06f, op.bottom, t + .08f, .04f);   // sill
        }
        x = b;
    }
    put(wall, x, L * .5f, 0, h, t, 0);
}
std::vector<float> spread(float L, float spacing, float margin, float minWidth) {
    std::vector<float> c;
    int n = int(std::floor((L - 2 * margin) / spacing)) + 1;
    if (L - 2 * margin < minWidth) n = 0;
    n = std::max(0, std::min(n, 64));
    for (int i = 0; i < n; ++i) c.push_back((float(i) - float(n - 1) * .5f) * spacing);
    return c;
}

void building(Out& o, const Values& v, Rng& r) {
    const float w = v.at("width"), d = v.at("depth"), fh = v.at("floorHeight"), t = v.at("wallThickness"), plinth = v.at("plinth");
    const int floors = int(v.at("floors")), style = int(v.at("style"));
    const float ww = std::min(v.at("windowWidth"), v.at("windowSpacing") - 0.3f), wh = std::min(v.at("windowHeight"), fh - 0.8f);
    o.material("wall", jitterColor(r, pick(r, {{.86f, .82f, .74f}, {.78f, .55f, .42f}, {.66f, .68f, .7f}, {.9f, .88f, .84f}, {.6f, .36f, .28f}}), .06f), .85f);
    o.material("trim", jitterColor(r, pick(r, {{.94f, .93f, .9f}, {.35f, .33f, .3f}, {.55f, .5f, .45f}}), .05f), .7f);
    o.material("glass", {.32f, .42f, .5f}, .08f, .3f);
    o.material("door", jitterColor(r, pick(r, {{.36f, .22f, .14f}, {.2f, .28f, .35f}, {.5f, .12f, .1f}}), .08f), .6f);
    o.material("roof", jitterColor(r, pick(r, {{.45f, .2f, .15f}, {.3f, .3f, .32f}, {.22f, .25f, .2f}, {.5f, .38f, .28f}}), .08f), .75f);
    o.box("trim", {0, plinth * .5f, 0}, {w + .1f, plinth, d + .1f});
    const float top = plinth + float(floors) * fh;
    // Sides: front +Z (yaw 0), right +X, back -Z, left -X; front / back span the width, sides fit between them.
    const float yaws[4] = {0, kPi * .5f, kPi, -kPi * .5f};
    const int doorSide = 0;
    for (int s = 0; s < 4; ++s) {
        const float L = (s % 2 == 0) ? w : d - 2 * t, z0 = ((s % 2 == 0) ? d : w) * .5f - t * .5f;
        auto centres = spread(L, v.at("windowSpacing"), .7f, ww);
        for (int f = 0; f < floors; ++f) {
            std::vector<Opening> ops;
            const float sill = f == 0 ? std::min(0.9f, fh - wh - 0.3f) : std::min(0.9f, fh - wh - 0.25f);
            for (float c : centres) ops.push_back({c, ww, std::max(sill, .2f), std::max(sill, .2f) + wh, false});
            if (f == 0 && s == doorSide) {
                const float dw = std::min(1.2f, L - .6f), dh = std::min(2.2f, fh - .3f);
                if (dw > .5f) {
                    // The door replaces the window closest to the centre (or sits between two).
                    size_t best = 0;
                    for (size_t i = 1; i < ops.size(); ++i) if (std::abs(ops[i].center) < std::abs(ops[best].center)) best = i;
                    if (!ops.empty() && std::abs(ops[best].center) < v.at("windowSpacing") * .5f) ops.erase(ops.begin() + long(best));
                    for (auto it = ops.begin(); it != ops.end();)
                        it = std::abs(it->center) < (dw + ww) * .5f + .2f ? ops.erase(it) : it + 1;
                    ops.push_back({0, dw, 0, dh, true});
                    o.box("trim", yawPoint(yaws[s], {0, plinth * .5f, z0 + t * .5f + .3f}), {dw + .6f, plinth, .6f}, {0, yaws[s], 0});   // step
                }
            }
            wallRun(o, yaws[s], z0, L, t, plinth + float(f) * fh, fh, ops, "wall", "glass", "trim", "door");
        }
    }
    for (int f = 1; f < floors; ++f) o.box("trim", {0, plinth + float(f) * fh, 0}, {w + .1f, .14f, d + .1f});
    const float ov = v.at("overhang"), rise = std::max(.2f, v.at("roofPitch") * d * .5f);
    if (style == 0) {   // flat roof with a parapet
        o.box("roof", {0, top + .1f, 0}, {w, .2f, d});
        const float ph = .45f, pt = .2f;
        o.box("trim", {0, top + ph * .5f, d * .5f - pt * .5f}, {w + .04f, ph, pt});
        o.box("trim", {0, top + ph * .5f, -d * .5f + pt * .5f}, {w + .04f, ph, pt});
        o.box("trim", {w * .5f - pt * .5f, top + ph * .5f, 0}, {pt, ph, d - 2 * pt});
        o.box("trim", {-w * .5f + pt * .5f, top + ph * .5f, 0}, {pt, ph, d - 2 * pt});
    } else if (style == 1) {   // gable: ridge along X, wall-coloured gable ends, two roof slabs
        o.box("wall", {0, top + rise * .5f, 0}, {w, rise, d}, {}, 1, 0);
        const float ang = std::atan2(rise, d * .5f), th = .14f, half = d * .5f + ov;
        const float eaveY = top - ov * std::tan(ang), len = half / std::cos(ang);
        for (float sz : {1.f, -1.f}) {
            const float a = sz * ang;
            o.box("roof", {0, (eaveY + top + rise) * .5f + std::cos(ang) * th * .5f, sz * (half * .5f + std::sin(ang) * th * .5f)},
                  {w + 2 * ov, th, len + th * std::tan(ang)}, {a, 0, 0});
        }
    } else if (style == 2) {   // hip
        const float W = w + 2 * ov, D = d + 2 * ov;
        o.box("roof", {0, top + rise * .5f, 0}, {W, rise, D}, {}, std::max(0.f, (W - D) / W), 0);
    } else {   // shed: one slope falling toward +Z
        const float D = d + 2 * ov;
        o.box("wall", {0, top + rise * .5f, 0}, {w, rise, d}, {}, 1, 0, 0, -1);   // right-angled wedge, high at the back
        const float slope = std::atan2(rise, d);
        o.box("roof", {0, top + rise * .5f + .08f / std::cos(slope), 0}, {w + 2 * ov, .16f, D / std::cos(slope)}, {slope, 0, 0});
    }
    if (style != 0 && r.chance(v.at("chimney"))) {
        const float cx = r.range(-w * .3f, w * .3f), cz = r.range(-d * .25f, d * .25f);
        const float h = rise + .9f;
        o.box("trim", {cx, top + h * .5f, cz}, {.6f, h, .6f});
    }
}

void room(Out& o, const Values& v, Rng& r) {
    const float w = v.at("width"), d = v.at("depth"), h = v.at("height"), t = v.at("wallThickness"), ft = .12f;
    o.material("wall", jitterColor(r, pick(r, {{.92f, .9f, .86f}, {.82f, .86f, .8f}, {.86f, .8f, .74f}, {.78f, .82f, .88f}}), .04f), .9f);
    o.material("floor", jitterColor(r, pick(r, {{.55f, .38f, .24f}, {.7f, .56f, .4f}, {.45f, .45f, .45f}}), .08f), .6f);
    o.material("trim", {.95f, .95f, .93f}, .6f);
    o.material("glass", {.6f, .75f, .85f}, .05f, .2f);
    o.material("door", jitterColor(r, {.5f, .35f, .22f}, .1f), .6f);
    o.box("floor", {0, ft * .5f, 0}, {w + 2 * t, ft, d + 2 * t});
    const float yaws[4] = {0, kPi * .5f, kPi, -kPi * .5f};
    std::vector<std::vector<Opening>> ops(4);
    const float L[4] = {w + 2 * t, d, w + 2 * t, d};
    // Doors on random sides at random places, then windows spread over the remaining space.
    for (int i = 0; i < int(v.at("doors")); ++i) {
        const int s = r.integer(0, 3);
        const float dw = .9f, room_ = (s % 2 == 0 ? w : d) - dw - .4f;
        if (room_ <= 0) continue;
        const float c = r.range(-room_ * .5f, room_ * .5f);
        bool clash = false;
        for (auto& e : ops[s]) clash = clash || std::abs(e.center - c) < dw + .3f;
        if (!clash) ops[s].push_back({c, dw, 0, std::min(2.05f, h - .25f), true});
    }
    for (int i = 0, tries = 0; i < int(v.at("windows")) && tries < 64; ++tries) {
        const int s = r.integer(0, 3);
        const float ww = std::min(1.2f, (s % 2 == 0 ? w : d) * .4f), room_ = (s % 2 == 0 ? w : d) - ww - .4f;
        if (room_ <= 0 || h < 1.6f) continue;
        const float c = r.range(-room_ * .5f, room_ * .5f);
        bool clash = false;
        for (auto& e : ops[s]) clash = clash || std::abs(e.center - c) < (e.width + ww) * .5f + .25f;
        if (clash) continue;
        const float b = std::min(.85f, h * .32f);
        ops[s].push_back({c, ww, b, std::min(b + 1.3f, h - .3f), false});
        ++i;
    }
    for (int s = 0; s < 4; ++s) {
        const float z0 = ((s % 2 == 0) ? d : w) * .5f + t * .5f;
        wallRun(o, yaws[s], z0, L[s], t, ft, h, ops[s], "wall", "glass", "trim", "door");
        if (v.at("skirting") > 0) {
            // Skirting pieces between doors along the inner face.
            float x = -((s % 2 == 0) ? w : d) * .5f;
            auto sorted = ops[s];
            std::sort(sorted.begin(), sorted.end(), [](auto& a, auto& b) { return a.center < b.center; });
            auto skirt = [&](float x0, float x1) {
                if (x1 - x0 > .02f) o.box("trim", yawPoint(yaws[s], {(x0 + x1) * .5f, ft + .05f, z0 - t * .5f - .01f}), {x1 - x0, .1f, .02f}, {0, yaws[s], 0});
            };
            for (auto& e : sorted)
                if (e.door) { skirt(x, e.center - e.width * .5f); x = e.center + e.width * .5f; }
            skirt(x, ((s % 2 == 0) ? w : d) * .5f);
        }
    }
    if (v.at("ceiling") > 0) o.box("wall", {0, ft + h + .06f, 0}, {w + 2 * t, .12f, d + 2 * t});
}

void stairs(Out& o, const Values& v, Rng& r) {
    const float H = v.at("height"), W = v.at("width"), run = v.at("run");
    const int style = int(v.at("style")), rails = int(v.at("railing"));
    const bool solid = v.at("solid") > 0;
    const int n = std::clamp(int(std::round(H / v.at("rise"))), 2, 160);
    const float rise = H / float(n);
    o.material("tread", jitterColor(r, pick(r, {{.55f, .38f, .24f}, {.62f, .62f, .6f}, {.75f, .66f, .52f}}), .06f), .6f);
    o.material("frame", jitterColor(r, pick(r, {{.25f, .25f, .27f}, {.45f, .3f, .2f}, {.85f, .85f, .82f}}), .05f), .5f, .3f);
    o.sides = 8;
    struct Post { float3 p; };
    std::vector<std::vector<float3>> railTops(2);
    // One straight flight in local space (x across, +z forward) moved by yaw about Y and an origin.
    auto flight = [&](float3 origin, float yaw, int first, int count) {
        auto at = [&](float3 p) { const float3 q = yawPoint(yaw, p); return float3{origin.x + q.x, origin.y + q.y, origin.z + q.z}; };
        for (int i = 0; i < count; ++i) {
            const float y1 = float(first + i + 1) * rise - origin.y;   // local to the flight origin
            if (solid) {
                o.box("tread", at({0, y1 * .5f, (float(i) + .5f) * run}), {W, y1, run}, {0, yaw, 0});
            } else {
                o.box("tread", at({0, y1 - .025f, (float(i) + .5f) * run + .015f}), {W, .05f, run + .03f}, {0, yaw, 0});
            }
        }
        const float len = float(count) * run, hh = float(count) * rise, ang = std::atan2(hh, len);
        if (!solid)
            for (float sx : {-1.f, 1.f})
                o.box("frame", at({sx * (W * .5f + .03f), hh * .5f + .14f * std::cos(ang) + float(first) * rise - origin.y, len * .5f}),
                      {.05f, .28f, std::sqrt(len * len + hh * hh)}, {-ang, yaw, 0});   // lowest corner on the flight base
        for (int side = 0; side < rails; ++side) {
            const float sx = side == 0 ? 1.f : -1.f;
            for (int i = 0; i <= count; i += std::max(1, count / 4)) {
                const float3 base = at({sx * (W * .5f - .05f), float(first + i) * rise - origin.y + (i < count ? rise : 0), (float(i) + .5f) * run});
                const float3 tip{base.x, base.y + .9f, base.z};
                o.tube("frame", base, tip, .02f, .02f);
                railTops[size_t(side)].push_back(tip);
            }
        }
    };
    if (style == 0) {
        flight({0, 0, 0}, 0, 0, n);
    } else if (style == 1 || style == 2) {
        const int n1 = n / 2, n2 = n - n1;
        const float yLand = float(n1) * rise, zLand = float(n1) * run;
        flight({0, 0, 0}, 0, 0, n1);
        if (style == 1) {
            o.box("tread", {0, yLand - .05f, zLand + W * .5f}, {W, .1f, W});
            flight({W * .5f, yLand, zLand + W * .5f}, kPi * .5f, n1, n2);
        } else {
            const float gap = .1f;
            o.box("tread", {(W + gap) * .5f, yLand - .05f, zLand + W * .5f}, {2 * W + gap, .1f, W});
            flight({W + gap, yLand, zLand}, kPi, n1, n2);
        }
    } else {   // spiral around a column at the origin
        const float R = std::max(W, .6f), turn = 2 * kPi * H / std::max(2.2f, std::min(3.2f, float(n) * run * 1.2f / (2 * kPi * R * .6f) * 2.6f));
        const float step = turn / float(n), chord = std::max(.2f, step * R * 1.05f);
        o.tube("frame", {0, 0, 0}, {0, H + 1, 0}, .1f, .1f);
        std::vector<float3> railTips;
        for (int i = 0; i < n; ++i) {
            const float a = step * float(i), y = float(i + 1) * rise;
            const float3 c = yawPoint(a, {R * .5f + .05f, y - .025f, 0});
            o.box("tread", c, {R - .05f, .05f, chord}, {0, a, 0}, 1, 1);
            if (rails > 0) {
                const float3 base = yawPoint(a, {R - .04f, y, 0}), tip{base.x, base.y + .9f, base.z};
                o.tube("frame", base, tip, .015f, .015f);
                railTips.push_back(tip);
            }
        }
        // Smooth helical handrail: a round profile swept along a Catmull-Rom curve through the post tops (Curves).
        if (railTips.size() >= 2) {
            auto points = Json::array();
            for (auto& t : railTips) points.push(vec({t.x, t.y, t.z}));
            auto path = Json::object();
            path.set("type", Json::string("catmullRom"));
            path.set("points", points);
            path.set("samples", Json::number(int64_t(4)));
            auto node = Json::parse(R"({"id":"handrail","material":"frame","geometry":{"kind":"sweep","profile":{"type":"circle","radius":0.025,"samples":8},"up":[0,1,0]}})");
            Json geo = node["geometry"];
            geo.set("path", path);
            node.set("geometry", geo);
            o.nodes.push_back(node);
        }
    }
    for (auto& tops : railTops)
        for (size_t i = 1; i < tops.size(); ++i) o.tube("frame", tops[i - 1], tops[i], .025f, .025f);
}

void fence(Out& o, const Values& v, Rng& r, const Json& path) {
    std::vector<float3> pts;
    if (path.isObject()) {
        // A curve (docs/modeling.md "Curves": catmullRom, bezier, circle, rect, rounded polyline) in the XZ plane,
        // resampled by arclength so posts stand at even spacing along it.
        const CurveSamples probe = sampleCurve(path, 2);
        require(probe.points.size() >= 2 && !probe.length.empty(), "fence path curve is empty");
        const float total = probe.length.back();
        require(total > 0.05f && total <= 5000, "fence path length must be 0.05..5000 m");
        Json spec = path;
        const int n = std::clamp(int(std::ceil(total / std::max(.25f, v.at("postSpacing") * .5f))), 2, 1024);
        spec.set("resample", Json::number(int64_t(probe.closed ? n : n + 1)));
        const CurveSamples c = sampleCurve(spec, 2);
        for (auto& q : c.points) pts.push_back({q.x, 0, q.y});
        if (c.closed && !c.points.empty()) pts.push_back({c.points[0].x, 0, c.points[0].y});
    } else if (path.isArray() && path.size() >= 2) {
        require(path.size() <= 256, "fence path has at most 256 points");
        for (auto& p : path.items()) {
            require(p.isArray() && p.size() == 2, "fence path points are [x, z]");
            pts.push_back({number(p[0], 0, "path"), 0, number(p[1], 0, "path")});
        }
    } else {
        const float L = v.at("length");
        pts = {{-L * .5f, 0, 0}, {L * .5f, 0, 0}};
    }
    const float H = v.at("height"), wear = v.at("wear");
    const int style = int(v.at("style"));
    o.material("wood", jitterColor(r, pick(r, {{.55f, .4f, .26f}, {.85f, .84f, .8f}, {.42f, .3f, .2f}, {.5f, .5f, .48f}}), .08f), .8f);
    o.material("stone", jitterColor(r, pick(r, {{.55f, .53f, .5f}, {.62f, .55f, .46f}, {.45f, .44f, .43f}}), .06f), .95f);
    for (size_t s = 0; s + 1 < pts.size(); ++s) {
        const float3 a = pts[s], b = pts[s + 1], dlt = b - a;
        const float len = std::sqrt(dlt.x * dlt.x + dlt.z * dlt.z);
        if (len < 1e-3f) continue;
        const float yaw = std::atan2(-dlt.z, dlt.x);   // local +X along the segment
        auto at = [&](float x, float y, float z) { const float3 q = yawPoint(yaw, {x, y, z}); return float3{a.x + q.x, y, a.z + q.z}; };
        if (style == 3) {   // dry stone wall: rows of jittered blocks and a coping
            const float bh = .22f, depth = .45f;
            const int rows = std::max(1, int(H / bh));
            for (int row = 0; row < rows; ++row) {
                float x = row % 2 ? -r.range(.1f, .3f) : 0;
                while (x < len) {
                    const float bl = r.range(.35f, .75f), x1 = std::min(len, x + bl), x0 = std::max(0.f, x);
                    if (x1 - x0 > .05f)
                        o.box("stone", at((x0 + x1) * .5f, (float(row) + .5f) * bh, r.range(-.02f, .02f)),
                              {x1 - x0 - .02f, bh * r.range(.85f, 1.f), depth * r.range(.9f, 1.f)}, {r.range(-.03f, .03f), yaw + r.range(-.04f, .04f), 0});
                    x = x1;
                }
            }
            o.box("stone", at(len * .5f, float(rows) * bh + .06f, 0), {len + .05f, .12f, depth + .08f}, {0, yaw, 0});
            continue;
        }
        const int posts = std::max(1, int(std::ceil(len / v.at("postSpacing"))));
        for (int i = 0; i <= posts; ++i) {
            if (i == 0 && s > 0) continue;   // shared corner post
            const float x = len * float(i) / float(posts), lean = r.chance(wear) ? r.range(-.08f, .08f) : 0;
            o.box("wood", at(x, (H + .1f) * .5f, 0), {.1f, H + .1f, .1f}, {lean, yaw, r.range(-.02f, .02f)});
        }
        if (style == 1) {   // rails
            for (float y : {H * .35f, H * .75f})
                o.box("wood", at(len * .5f, y, .07f), {len, .12f, .04f}, {0, yaw, 0});
        } else {
            const float bw = style == 0 ? .09f : .14f, gap = style == 0 ? .07f : .005f;
            for (float y : {H * .25f, H * .75f}) o.box("wood", at(len * .5f, y, .06f), {len, .08f, .03f}, {0, yaw, 0});
            for (float x = .08f; x + bw * .5f < len - .05f; x += bw + gap) {
                if (r.chance(wear * .5f)) continue;   // missing board
                const float h = (style == 0 ? H - bw * .5f : H - .05f) * r.range(.97f, 1.f), tilt = r.chance(wear) ? r.range(-.06f, .06f) : 0;
                o.box("wood", at(x, h * .5f, .09f), {bw, h, .02f}, {0, yaw, tilt});
                if (style == 0) o.box("wood", at(x, h + bw * .25f, .09f), {bw, bw * .5f, .02f}, {0, yaw, tilt}, 0, 1);   // pointed top
            }
            if (style == 2) o.box("wood", at(len * .5f, H, .09f), {len + .02f, .05f, .06f}, {0, yaw, 0});
        }
    }
}

// ---- vegetation
float3 unitv(float3 v) { return gen_detail::unit(v); }
float3 perpendicular(float3 d, float phi) {
    float3 u, w;
    gen_detail::frame(unitv(d), u, w);
    return {u.x * std::cos(phi) + w.x * std::sin(phi), u.y * std::cos(phi) + w.y * std::sin(phi), u.z * std::cos(phi) + w.z * std::sin(phi)};
}
struct TreeGrow {
    Out& o;
    Rng& r;
    int levels, children, style;
    float spread, gnarl, leafSize, leafDensity;
    size_t segBudget = 3000, cardBudget = 2500;
    std::vector<float3> tips;   // canopy anchors for low-poly / conifer styles
    void leaves(float3 p, float3 dir, float scale) {
        if (style != 0) return;
        const int n = std::max(1, int(std::round(leafDensity * 2.f * r.range(.6f, 1.4f))));
        for (int i = 0; i < n && o.cards["leaves"].size() < cardBudget; ++i) {
            const float3 c{p.x + r.range(-.3f, .3f) * scale, p.y + r.range(-.15f, .25f) * scale, p.z + r.range(-.3f, .3f) * scale};
            const float3 axis = unitv({dir.x * .5f + r.range(-.3f, .3f), 1, dir.z * .5f + r.range(-.3f, .3f)});
            o.card("leaves", c, axis, leafSize * r.range(.75f, 1.25f) * std::max(.5f, scale), r.range(0, 2 * kPi));
        }
    }
    void grow(float3 p, float3 dir, float len, float r0, float r1, int level) {
        const int segs = level == 0 ? 6 : 4;
        float3 d = unitv(dir);
        const float tropism = style == 3 ? .05f : level == 0 ? .25f : .12f;
        // Children: exactly `children` per branch (one more on the trunk), spread over the upper segments.
        const int first = level == 0 ? 2 : 1, count = level < levels ? children + (level == 0 ? 1 : 0) : 0;
        std::vector<int> at(size_t(segs), 0);
        for (int k = 0; k < count; ++k)
            ++at[size_t(std::min(segs - 1, first + int((float(k) + r.range(0, .9f)) * float(segs - first) / float(count))))];
        for (int s = 0; s < segs; ++s) {
            if (o.tubes["bark"].size() >= segBudget) return;
            const float ta = float(s) / float(segs), tb = float(s + 1) / float(segs);
            const float ra = r0 + (r1 - r0) * ta, rb = r0 + (r1 - r0) * tb;
            d = unitv({d.x + r.range(-gnarl, gnarl) * .5f, d.y + r.range(-gnarl, gnarl) * .3f + tropism * (level == 0 ? 1.f : .5f), d.z + r.range(-gnarl, gnarl) * .5f});
            if (level > 0 && style != 3) d = unitv({d.x, d.y - .04f * float(level), d.z});
            const float3 q{p.x + d.x * len / float(segs), p.y + d.y * len / float(segs), p.z + d.z * len / float(segs)};
            o.tube("bark", p, q, ra, rb);
            for (int k = 0; k < at[size_t(s)]; ++k) {
                const float phi = r.range(0, 2 * kPi), sp = spread * r.range(.7f, 1.2f);
                const float3 side = perpendicular(d, phi);
                const float3 cd{d.x * std::cos(sp) + side.x * std::sin(sp), d.y * std::cos(sp) + side.y * std::sin(sp), d.z * std::cos(sp) + side.z * std::sin(sp)};
                const float clen = len * r.range(.45f, .65f) * (1.1f - ta * .5f);
                grow(q, cd, clen, rb * .6f, std::max(.004f, rb * .12f), level + 1);
            }
            if (level == levels && s >= segs / 2) leaves(q, d, 1.f);
            p = q;
        }
        if (level == levels || level >= 1) tips.push_back(p);
        if (level == levels) leaves(p, d, 1.2f);
    }
};

void tree(Out& o, const Values& v, Rng& r) {
    const float H = v.at("height"), tr = v.at("trunkRadius");
    const int style = int(v.at("style"));
    o.material("bark", jitterColor(r, pick(r, {{.36f, .27f, .2f}, {.45f, .4f, .34f}, {.28f, .22f, .18f}, {.75f, .74f, .7f}}), .08f), .9f);
    const float3 leaf = jitterColor(r, pick(r, {{.25f, .45f, .16f}, {.35f, .52f, .2f}, {.18f, .36f, .14f}, {.5f, .55f, .18f}, {.62f, .4f, .12f}}), .1f);
    o.sides = 7;
    TreeGrow g{o, r, int(v.at("levels")), int(v.at("branches")), style, v.at("spread"), v.at("gnarl"), v.at("leafSize"), v.at("leafDensity"), 3000, 2500, {}};
    if (style == 1) {   // conifer: straight trunk, short drooping whorls, stacked cone tiers
        o.material("needles", jitterColor(r, {.16f, .32f, .17f}, .12f), .85f);
        o.tube("bark", {0, 0, 0}, {r.range(-.05f, .05f) * H, H * .97f, r.range(-.05f, .05f) * H}, tr, tr * .1f);
        const int tiers = std::clamp(int(std::round(H / 1.3f)), 3, 9);
        const float crown = H * r.range(.18f, .26f);
        for (int i = 0; i < tiers; ++i) {
            const float f = float(i) / float(tiers), h = H * .75f / float(tiers) * 1.7f;
            const float y = H * (.22f + .7f * f) + h * .5f - h * .3f;
            auto node = Json::object();
            node.set("id", Json::string("tier" + std::to_string(i)));
            node.set("material", Json::string("needles"));
            node.set("translation", vec({r.range(-.03f, .03f) * H, y, r.range(-.03f, .03f) * H}));
            auto geo = Json::object();
            geo.set("kind", Json::string("cone"));
            geo.set("radius", num(crown * (1.1f - f * .85f) * r.range(.9f, 1.1f)));
            geo.set("height", num(h));
            geo.set("segments", Json::number(int64_t(10)));
            auto mods = Json::array();
            auto disp = Json::object();
            disp.set("kind", Json::string("displace"));
            disp.set("amplitude", num(crown * .06f));
            disp.set("frequency", num(3.f / crown));
            disp.set("seed", Json::number(int64_t(r.integer(0, 999999))));
            disp.set("octaves", Json::number(int64_t(2)));
            mods.push(disp);
            geo.set("modifiers", mods);
            node.set("geometry", geo);
            o.nodes.push_back(node);
        }
        return;
    }
    // Keep the whole skeleton within the segment budget (depth-first growth would otherwise starve later branches).
    for (;;) {
        double est = 6, width = g.children + 1;
        for (int l = 1; l <= g.levels; ++l, width *= g.children) est += 4 * width;
        if (est <= double(g.segBudget) || g.children <= 2) break;
        --g.children;
    }
    if (style == 0) o.material("leaves", leaf, .7f);
    g.grow({0, 0, 0}, {r.range(-.08f, .08f), 1, r.range(-.08f, .08f)}, H * (style == 2 ? .6f : .55f), tr, tr * .5f, 0);
    if (style == 2) {   // low-poly canopy: a few displaced spheres over the branch tips
        o.material("canopy", leaf, .8f);
        // Blobs spread around the crown centre (the branch tips set its height), so the canopy reads as several masses.
        float top = H * .65f;
        for (auto& t : g.tips) top = std::max(top, t.y);
        const float R = H * .26f;
        const float3 mid{0, std::max(top - R * .7f, H * .55f), 0};
        const int blobs = r.integer(4, 7);
        for (int i = 0; i < blobs; ++i) {
            const float a = r.range(0, 2 * kPi), k = i == 0 ? 0.f : r.range(.45f, .8f);
            const float3 c{mid.x + std::cos(a) * R * k, mid.y + (i == 0 ? 0.f : r.range(-.35f, .45f) * R), mid.z + std::sin(a) * R * k};
            auto node = Json::object();
            node.set("id", Json::string("blob" + std::to_string(i)));
            node.set("material", Json::string("canopy"));
            node.set("translation", vec({c.x, c.y, c.z}));
            node.set("geometry", Json::parse(R"({"kind":"sphere","segments":9,"rings":6,"modifiers":[{"kind":"displace","octaves":2}]})"));
            Json geo = node["geometry"];
            geo.set("radius", num(R * (i == 0 ? .85f : r.range(.5f, .7f))));
            Json mods = geo["modifiers"];
            mods.at(0).set("amplitude", num(R * .12f));
            mods.at(0).set("frequency", num(1.5f / R));
            mods.at(0).set("seed", Json::number(int64_t(r.integer(0, 999999))));
            geo.set("modifiers", mods);
            node.set("geometry", geo);
            o.nodes.push_back(node);
        }
    }
}

void bush(Out& o, const Values& v, Rng& r) {
    const float R = v.at("radius"), H = v.at("height");
    const int style = int(v.at("style"));
    o.material("stems", jitterColor(r, {.35f, .28f, .2f}, .1f), .9f);
    const float3 leaf = jitterColor(r, pick(r, {{.22f, .42f, .16f}, {.3f, .48f, .2f}, {.4f, .45f, .15f}, {.5f, .25f, .2f}}), .1f);
    o.sides = 5;
    const int stems = r.integer(4, 8);
    for (int i = 0; i < stems; ++i) {
        const float a = r.range(0, 2 * kPi), lean = r.range(.2f, .7f);
        const float3 top{std::cos(a) * R * lean, H * r.range(.6f, .9f), std::sin(a) * R * lean};
        o.tube("stems", {0, 0, 0}, {top.x * .5f, top.y * .55f, top.z * .5f}, .025f * R + .01f, .018f * R + .006f);
        o.tube("stems", {top.x * .5f, top.y * .55f, top.z * .5f}, top, .018f * R + .006f, .004f);
    }
    if (style == 0) {
        o.material("leaves", leaf, .7f);
        const int n = std::clamp(int(std::round(28 * v.at("density") * R * H)), 6, 1500);
        for (int i = 0; i < n; ++i) {
            // Points in a squashed dome, denser near the outside.
            const float a = r.range(0, 2 * kPi), e = std::acos(r.range(0.f, 1.f)), k = std::cbrt(r.range(.35f, 1.f));
            const float3 c{std::cos(a) * std::sin(e) * R * k, H * .2f + std::cos(e) * (H * .8f) * k, std::sin(a) * std::sin(e) * R * k};
            const float size = v.at("leafSize") * r.range(.7f, 1.3f);
            o.card("leaves", {c.x, std::max(c.y, size * .72f), c.z}, unitv({c.x * .4f, 1, c.z * .4f}), size, r.range(0, 2 * kPi));
        }
    } else {
        o.material("canopy", leaf, .8f);
        const int blobs = r.integer(3, 5);
        for (int i = 0; i < blobs; ++i) {
            const float a = r.range(0, 2 * kPi), off = i == 0 ? 0 : r.range(.3f, .55f) * R, br = (i == 0 ? .75f : r.range(.45f, .65f)) * R;
            const float rad = std::min(br, H * .55f);
            auto node = Json::parse(R"({"material":"canopy","geometry":{"kind":"sphere","segments":8,"rings":6,"modifiers":[{"kind":"displace","octaves":2}]}})");
            node.set("id", Json::string("blob" + std::to_string(i)));
            node.set("translation", vec({std::cos(a) * off, std::max(rad * 1.18f, H - rad * 1.1f), std::sin(a) * off}));
            Json geo = node["geometry"];
            geo.set("radius", num(rad));
            Json mods = geo["modifiers"];
            mods.at(0).set("amplitude", num(rad * .14f));
            mods.at(0).set("frequency", num(1.6f / rad));
            mods.at(0).set("seed", Json::number(int64_t(r.integer(0, 999999))));
            geo.set("modifiers", mods);
            node.set("geometry", geo);
            o.nodes.push_back(node);
        }
    }
}

// ---- rocks: signed distance volumes (volumeCsg, existing GPU twins)
Json rockGeometry(Rng& r, float size, int style, float roughness, int facets, int lumps, int resolution) {
    float3 s{size, size * r.range(.55f, .8f), size * r.range(.7f, 1.f)};
    if (style == 1) s = {size, size * r.range(.22f, .35f), size * r.range(.6f, .9f)};
    if (style == 2) s = {size * r.range(.45f, .6f), size * r.range(1.4f, 2.2f), size * r.range(.45f, .6f)};
    auto fields = Json::array();
    auto field = [&](Json f) { fields.push(std::move(f)); };
    auto obj = [](std::initializer_list<std::pair<const char*, Json>> kv) {
        auto j = Json::object();
        for (auto& [k, v] : kv) j.set(k, v);
        return j;
    };
    auto S = [](const std::string& t) { return Json::string(t); };
    field(obj({{"id", S("body")}, {"op", S("ellipsoid")}, {"center", vec({0, 0, 0})}, {"size", vec({s.x, s.y, s.z})}}));
    std::string root = "body";
    for (int i = 0; i < lumps; ++i) {
        const std::string id = "lump" + std::to_string(i), u = "u" + std::to_string(i);
        field(obj({{"id", S(id)}, {"op", S("ellipsoid")},
                   {"center", vec({r.range(-.3f, .3f) * s.x, r.range(-.1f, .25f) * s.y, r.range(-.3f, .3f) * s.z})},
                   {"size", vec({s.x * r.range(.45f, .75f), s.y * r.range(.45f, .75f), s.z * r.range(.45f, .75f)})}}));
        field(obj({{"id", S(u)}, {"op", S("smoothUnion")}, {"a", S(root)}, {"b", S(id)}, {"k", num(size * .12f)}}));
        root = u;
    }
    for (int i = 0; i < facets; ++i) {
        // Plane solid below its local XZ plane; normal n = Rz Rx (0,1,0) for rotation (rx, 0, rz).
        const float rx = r.range(-1.3f, 1.3f) + (r.chance(.5f) ? kPi : 0.f), rz = r.range(-1.3f, 1.3f);
        const float3 nrm{-std::sin(rz) * std::cos(rx), std::cos(rz) * std::cos(rx), std::sin(rx)};
        // Support distance of the ellipsoid along n, then cut 20..45 % of it away.
        const float support = .5f * std::sqrt(nrm.x * nrm.x * s.x * s.x + nrm.y * nrm.y * s.y * s.y + nrm.z * nrm.z * s.z * s.z);
        const float dist = support * r.range(.55f, .8f);
        const std::string id = "cut" + std::to_string(i), c = "c" + std::to_string(i);
        field(obj({{"id", S(id)}, {"op", S("plane")}, {"center", vec({nrm.x * dist, nrm.y * dist, nrm.z * dist})}, {"rotation", vec({rx, 0, rz})}}));
        field(obj({{"id", S(c)}, {"op", S("smoothIntersect")}, {"a", S(root)}, {"b", S(id)}, {"k", num(size * .035f)}}));
        root = c;
    }
    if (roughness > 0) {
        field(obj({{"id", S("rough")}, {"op", S("noise")}, {"input", S(root)}, {"frequency", num(2.2f / size)},
                   {"amplitude", num(roughness * size)}, {"seed", Json::number(int64_t(r.integer(0, 999999)))}}));
        root = "rough";
    }
    const float floorY = -s.y * .3f;
    field(obj({{"id", S("ground")}, {"op", S("plane")}, {"center", vec({0, floorY, 0})}, {"rotation", vec({kPi, 0, 0})}}));
    field(obj({{"id", S("rock")}, {"op", S("intersect")}, {"a", S(root)}, {"b", S("ground")}}));
    const float m = 1.25f + roughness * 2;
    auto geo = Json::object();
    geo.set("kind", S("volumeCsg"));
    geo.set("resolution", Json::number(int64_t(resolution)));
    geo.set("min", vec({-s.x * .5f * m, floorY - size * .02f, -s.z * .5f * m}));
    geo.set("max", vec({s.x * .5f * m, s.y * .5f * m, s.z * .5f * m}));
    geo.set("fields", fields);
    geo.set("root", S("rock"));
    geo.set("lift", num(-floorY));   // read back by rock() for the node translation
    return geo;
}
void rock(Out& o, const Values& v, Rng& r) {
    const int style = int(v.at("style"));
    o.material("stone", jitterColor(r, pick(r, {{.5f, .49f, .47f}, {.58f, .53f, .46f}, {.42f, .41f, .4f}, {.55f, .45f, .38f}}), .07f), .95f);
    const int count = style == 3 ? r.integer(3, 5) : 1;
    for (int i = 0; i < count; ++i) {
        const float size = v.at("size") * (i == 0 ? 1.f : r.range(.35f, .65f));
        Json geo = rockGeometry(r, size, style == 3 ? (i == 0 ? 0 : r.integer(0, 1)) : style, v.at("roughness"), int(v.at("facets")), int(v.at("lumps")),
                                int(v.at("resolution")));
        const float lift = number(geo["lift"], 0, "lift");
        geo.erase("lift");
        const float a = r.range(0, 2 * kPi), off = i == 0 ? 0 : v.at("size") * r.range(.55f, .85f);
        auto node = Json::object();
        node.set("id", Json::string(count == 1 ? "rock" : "rock" + std::to_string(i)));
        node.set("material", Json::string("stone"));
        node.set("translation", vec({std::cos(a) * off, lift, std::sin(a) * off}));
        const float yaw = r.range(0, 2 * kPi);
        node.set("rotation", vec({0, std::sin(yaw * .5f), 0, std::cos(yaw * .5f)}));
        node.set("geometry", geo);
        o.nodes.push_back(node);
    }
}

Out run(const Kind& kind, const Values& v, uint64_t seed, const Json& spec) {
    Out o;
    Rng r(mixSeed(seed, 0x51));
    const std::string id = kind.id;
    if (id == "building") building(o, v, r);
    else if (id == "room") room(o, v, r);
    else if (id == "stairs") stairs(o, v, r);
    else if (id == "fence") fence(o, v, r, spec["path"]);
    else if (id == "tree") tree(o, v, r);
    else if (id == "bush") bush(o, v, r);
    else rock(o, v, r);
    return o;
}

// Writes the element lists as nodes (one per role) followed by the extra nodes.
Json nodesOf(const Out& o) {
    auto nodes = Json::array();
    auto elements = [&](const std::string& role, const char* kind, const char* key, auto& list, Json extra) {
        auto node = Json::object();
        node.set("id", Json::string(role + (std::string(kind) == "boxes" ? "" : std::string("_") + kind)));
        node.set("material", Json::string(role));
        auto geo = Json::object();
        geo.set("kind", Json::string(kind));
        for (auto& [k, val] : extra.members()) geo.set(k, val);
        auto arr = Json::array();
        for (auto& e : list) {
            auto row = Json::array();
            for (float f : e) row.push(num(f));
            arr.push(row);
        }
        geo.set(key, arr);
        node.set("geometry", geo);
        nodes.push(node);
    };
    for (auto& [role, list] : o.boxes) elements(role, "boxes", "boxes", list, Json::object());
    for (auto& [role, list] : o.tubes) {
        auto extra = Json::object();
        extra.set("sides", Json::number(int64_t(o.sides)));
        elements(role, "skeleton", "segments", list, extra);
    }
    for (auto& [role, list] : o.cards) elements(role, "foliage", "cards", list, Json::object());
    for (auto& n : o.nodes) nodes.push(n);
    return nodes;
}
Json materialsOf(const Out& o) {
    auto mats = Json::array();
    for (auto& m : o.materials) {
        auto j = Json::object();
        j.set("id", Json::string(m.name));
        j.set("color", vec({m.color.x, m.color.y, m.color.z, 1}));
        j.set("roughness", num(m.roughness));
        j.set("metallic", num(m.metallic));
        mats.push(j);
    }
    return mats;
}
uint64_t seedOf(const Json& v) {
    if (v.isNull()) return 1;
    require(v.isNumber() && v.toDouble() >= 0 && v.toDouble() <= 2147483647.0 && std::floor(v.toDouble()) == v.toDouble(),
            "generator seed must be an integer in [0, 2147483647]");
    return uint64_t(v.toDouble());
}
// Generator parameters may reference document parameters ({"param": name, scale?, offset?}).
Json bindDocumentParameters(const Json& given, const Json& docParameters) {
    if (!given.isObject()) return given;
    auto out = Json::object();
    for (auto& [k, v] : given.members()) {
        if (v.isObject() && v.has("param")) {
            const auto name = v.getStr("param");
            require(docParameters.has(name), "generator parameter '" + k + "' references unknown parameter '" + name + "'");
            out.set(k, Json::number(double(number(docParameters[name], 0, name) * number(v["scale"], 1, "scale") + number(v["offset"], 0, "offset")), 6));
        } else {
            out.set(k, v);
        }
    }
    return out;
}
} // namespace

Json generatorCatalog() {
    auto list = Json::array();
    for (auto& k : kinds()) {
        auto e = Json::object();
        e.set("id", Json::string(k.id));
        e.set("description", Json::string(k.description));
        auto styles = Json::array();
        std::string s = k.styles;
        for (size_t a = 0; !s.empty() && a <= s.size();) {
            const size_t b = std::min(s.find(',', a), s.size());
            styles.push(Json::string(s.substr(a, b - a)));
            a = b + 1;
        }
        e.set("styles", styles);
        auto params = Json::array();
        for (auto& p : k.params) {
            auto j = Json::object();
            j.set("name", Json::string(p.name));
            j.set("default", num(p.def));
            j.set("min", num(p.lo));
            j.set("max", num(p.hi));
            if (p.varyLo <= p.varyHi) j.set("vary", vec({p.varyLo, p.varyHi}));
            if (p.integer) j.set("integer", Json::fromBool(true));
            j.set("description", Json::string(p.description));
            params.push(j);
        }
        e.set("parameters", params);
        list.push(e);
    }
    auto out = Json::object();
    out.set("kinds", list);
    out.set("elementGeometry", Json::parse(R"(["boxes","skeleton","foliage"])"));
    out.set("seed", Json::string("integer 0..2147483647; same kind + parameters + seed = same document"));
    return out;
}

Json generateDocument(const std::string& kindId, const Json& parameters, uint64_t seed, const Json& options) {
    const Kind& kind = findKind(kindId);
    require(options.isNull() || options.isObject(), "generator options must be an object");
    require(seed <= 2147483647ull, "generator seed must be an integer in [0, 2147483647]");
    const bool vary = options["vary"].boolean(true), expanded = options["expanded"].boolean(true);
    Rng pr(mixSeed(seed, 0x9a));
    const Values v = resolve(kind, parameters, pr, vary);
    Json doc = emptyDocument();
    auto resolved = Json::object();
    for (auto& p : kind.params) resolved.set(p.name, num(v.at(p.name)));
    doc.set("generated", Json::object());
    doc.member("generated").set("kind", Json::string(kind.id));
    doc.member("generated").set("seed", Json::number(int64_t(seed)));
    doc.member("generated").set("parameters", resolved);
    if (!expanded) {
        auto node = Json::object();
        node.set("id", Json::string(kind.id));
        auto g = Json::object();
        g.set("kind", Json::string(kind.id));
        g.set("seed", Json::number(int64_t(seed)));
        g.set("parameters", resolved);
        if (options.has("path")) g.set("path", options["path"]);
        node.set("generator", g);
        doc.member("nodes").push(node);
        return doc;
    }
    const Out o = run(kind, v, seed, options);
    doc.set("materials", materialsOf(o));
    doc.set("nodes", nodesOf(o));
    return doc;
}

Json generatorVariants(const std::string& kind, const Json& parameters, uint64_t seed, int count, const Json& options) {
    require(count >= 1 && count <= 64, "variant count must be 1..64");
    auto out = Json::array();
    for (int i = 0; i < count; ++i) {
        const uint64_t s = i == 0 ? seed : (mixSeed(seed, uint64_t(i) + 0x1000) & 0x7fffffffull);
        Json doc = generateDocument(kind, parameters, s, options);
        auto e = Json::object();
        e.set("seed", Json::number(int64_t(s)));
        e.set("parameters", doc["generated"]["parameters"]);
        e.set("document", doc);
        out.push(e);
    }
    return out;
}

Json expandGenerators(const Json& doc) {
    bool any = false;
    for (auto& n : doc["nodes"].items()) any = any || n.has("generator");
    if (!any) return doc;
    Json next = doc;
    auto nodes = Json::array();
    Json materials = doc["materials"].isArray() ? doc["materials"] : Json::array();
    int generators = 0;
    for (auto& n : doc["nodes"].items()) {
        if (!n.has("generator")) {
            nodes.push(n);
            continue;
        }
        require(++generators <= 64, "a document has at most 64 generator nodes");
        const Json& g = n["generator"];
        require(g.isObject(), "generator must be an object");
        require(!n.has("geometry") && !n.has("instance"), "generator node '" + n.getStr("id") + "' cannot also have geometry or instance");
        const Kind& kind = findKind(g.getStr("kind"));
        const uint64_t seed = seedOf(g["seed"]);
        Rng pr(mixSeed(seed, 0x9a));
        const Values v = resolve(kind, bindDocumentParameters(g["parameters"], doc["parameters"]), pr, g["vary"].boolean(true));
        const Out o = run(kind, v, seed, g);
        const std::string id = n.getStr("id");
        const Json map = g["materials"].isObject() ? g["materials"] : Json::object();
        auto matId = [&](const std::string& name) { return map.has(name) ? map.getStr(name) : id + "." + name; };
        const Json mats = materialsOf(o), children = nodesOf(o);   // never range-for over a temporary's items()
        for (auto& m : mats.items()) {
            if (map.has(m.getStr("id"))) continue;
            Json mm = m;
            mm.set("id", Json::string(matId(m.getStr("id"))));
            bool exists = false;
            for (auto& e : materials.items()) exists = exists || e.getStr("id") == mm.getStr("id");
            if (!exists) materials.push(mm);
        }
        Json group = n;
        group.erase("generator");
        nodes.push(group);
        for (auto& child : children.items()) {
            Json c = child;
            c.set("id", Json::string(id + "." + child.getStr("id")));
            c.set("parent", Json::string(id));
            c.set("material", Json::string(matId(child.getStr("material"))));
            nodes.push(c);
        }
    }
    require(nodes.size() <= 512, "expanded document exceeds 512 nodes");
    next.set("nodes", nodes);
    next.set("materials", materials);
    return next;
}

bool generatorGeometry(const Json& s, Mesh& m) {
    const auto kind = s.getStr("kind");
    auto rows = [&](const char* key, size_t width, size_t cap) {
        const Json& list = s[key];
        require(list.isArray() && list.size() >= 1 && list.size() <= cap, kind + " needs 1.." + std::to_string(cap) + " " + key);
        std::vector<std::vector<float>> out;
        out.reserve(list.size());
        for (auto& row : list.items()) {
            require(row.isArray() && (row.size() == width || (kind == "boxes" && (row.size() == 6 || row.size() == 9 || row.size() == 11))),
                    kind + " " + key + " entries have " + std::to_string(width) + " numbers");
            std::vector<float> e;
            for (auto& x : row.items()) e.push_back(number(x, 0, key));
            out.push_back(std::move(e));
        }
        return out;
    };
    auto emit = [&](const GenVertex& g) {
        ModelVertex v{};
        v.pos = g.p;
        v.nrm = g.n;
        v.uv = g.uv;
        m.vertices.push_back(v);
    };
    if (kind == "boxes") {
        for (auto& e : rows("boxes", 13, 20000)) {
            GenBox b{0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0};
            for (size_t i = 0; i < e.size(); ++i) b[i] = e[i];
            require(b[3] > 0 && b[4] > 0 && b[5] > 0, "box sizes must be positive");
            require(b[9] >= 0 && b[9] <= 1 && b[10] >= 0 && b[10] <= 1, "box tapers must be 0..1");
            require(std::abs(b[11]) <= 1 && std::abs(b[12]) <= 1, "box shifts must be -1..1");
            const uint32_t base = uint32_t(m.vertices.size());
            for (uint32_t k = 0; k < kGenBoxVertices; ++k) emit(genBoxVertex(b, k));
            genQuadIndices(m.indices, base, 6);
        }
        return true;
    }
    if (kind == "skeleton") {
        const int64_t sides = s.getInt("sides", 7);
        require(sides >= 3 && sides <= 16, "skeleton sides must be 3..16");
        for (auto& e : rows("segments", 8, 20000)) {
            GenTube t;
            std::copy(e.begin(), e.end(), t.begin());
            require(t[6] > 0 && t[7] > 0, "skeleton radii must be positive");
            const uint32_t base = uint32_t(m.vertices.size());
            for (uint32_t k = 0; k < genTubeVertices(uint32_t(sides)); ++k) emit(genTubeVertex(t, k, uint32_t(sides)));
            genTubeIndices(m.indices, base, uint32_t(sides));
        }
        return true;
    }
    if (kind == "foliage") {
        for (auto& e : rows("cards", 8, 20000)) {
            GenCard c;
            std::copy(e.begin(), e.end(), c.begin());
            require(c[6] > 0, "foliage card size must be positive");
            const uint32_t base = uint32_t(m.vertices.size());
            for (uint32_t k = 0; k < kGenCardVertices; ++k) emit(genCardVertex(c, k));
            genQuadIndices(m.indices, base, 6);
        }
        return true;
    }
    return false;
}

} // namespace aiverse::modeling
