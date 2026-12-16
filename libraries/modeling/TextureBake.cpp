// Modeling library: texture baking of documents (docs/modeling.md, "Texture baking", 4.1.0).
// A visible node with a "bake" key gets textures baked from a detailed source surface (another node, usually a
// construction node, or the node itself) into its own UVs, and from it into each LOD level's UVs: tangent-space
// normals, ambient occlusion, curvature masks and procedural wear (edge wear, dirt, chips). The textures go into a
// material copy of the node (and per LOD level), so build(), GLB export and LivePatch packets carry them.
// The per-texel kernels are TextureBake.h (GPU twins GpuTextureBake.h, catalog modeling.texture_bake_trace and
// modeling.texture_bake_wear).
// GPU-TWIN: exempt — UV rasterization of target triangles into texels, welded source curvature, seam dilation and
// 8-bit encoding are linear setup / post passes over the mesh or texel list (memory bound, no per-texel search);
// the per-texel trace, occlusion and wear work runs in the twinned kernels.
#include "FurBuild.h"
#include <aiverselib/modeling/Fur.h>
#include <aiverselib/modeling/TextureBake.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <thread>

namespace aiverse::modeling {
namespace {

float3 color3(const Json& value, float3 fallback, const std::string& path) {
    if (value.isNull()) return fallback;
    require(value.isArray() && value.size() >= 3, path + " must be [r,g,b]");
    const float3 c{number(value[0], 0, path), number(value[1], 0, path), number(value[2], 0, path)};
    require(c.x >= 0 && c.y >= 0 && c.z >= 0 && c.x <= 1 && c.y <= 1 && c.z <= 1, path + " components must be 0..1");
    return c;
}
float unit(const Json& value, float fallback, const std::string& path) {
    const float v = number(value, fallback, path);
    require(v >= 0 && v <= 1, path + " must be 0..1");
    return v;
}

// Wear presets: starting points that keys written next to "preset" override.
const Json& wearPresets() {
    static const Json presets = Json::parse(R"({
 "paintedMetal":{"curvatureRadius":0.06,"noiseFrequency":9,"chipFrequency":28,
   "edge":{"amount":0.85,"width":0.35,"color":[0.56,0.57,0.58],"roughness":0.35,"metallic":1},
   "chips":{"amount":0.45,"color":[0.5,0.5,0.52],"roughness":0.4,"metallic":1},
   "dirt":{"amount":0.55,"color":[0.17,0.13,0.09],"roughness":0.95}},
 "oldMetal":{"curvatureRadius":0.08,"noiseFrequency":6,"chipFrequency":20,
   "edge":{"amount":0.7,"width":0.5,"color":[0.72,0.72,0.74],"roughness":0.25,"metallic":1},
   "chips":{"amount":0.3,"color":[0.36,0.19,0.08],"roughness":0.9,"metallic":0},
   "dirt":{"amount":0.75,"color":[0.24,0.14,0.07],"roughness":0.9}},
 "dustyStone":{"curvatureRadius":0.1,"noiseFrequency":5,"chipFrequency":16,
   "edge":{"amount":0.5,"width":0.45,"color":[0.78,0.76,0.72],"roughness":0.85,"metallic":0},
   "chips":{"amount":0.25,"color":[0.62,0.6,0.56],"roughness":0.95,"metallic":0},
   "dirt":{"amount":0.7,"color":[0.3,0.26,0.2],"roughness":1}}
})");
    return presets;
}

WearLayer layer(const Json& j, const Json& preset, const std::string& path, WearLayer fallback) {
    Json merged = preset.isObject() ? preset : Json::object();
    if (j.isObject())
        for (auto& [k, v] : j.members()) merged.set(k, v);
    else
        require(j.isNull(), path + " must be an object");
    WearLayer l = fallback;
    l.amount = unit(merged["amount"], 0, path + ".amount");
    l.color = color3(merged["color"], fallback.color, path + ".color");
    l.roughness = unit(merged["roughness"], fallback.roughness, path + ".roughness");
    l.metallic = unit(merged["metallic"], fallback.metallic, path + ".metallic");
    l.width = number(merged["width"], fallback.width, path + ".width");
    require(l.width > 0 && l.width <= 1, path + ".width must be in (0, 1]");
    return l;
}

WearSettings wearSettings(const Json& raw, const Material& mt, const std::string& path) {
    Json j = raw;
    if (j.isString()) {
        auto o = Json::object();
        o.set("preset", j);
        j = o;
    }
    require(j.isObject(), path + " must be a preset name or an object");
    Json preset = Json::object();
    if (j.has("preset")) {
        const auto name = j.getStr("preset");
        require(wearPresets().has(name), path + ": unknown wear preset '" + name + "'");
        preset = wearPresets()[name];
    }
    auto pick = [&](const char* key) { return j.has(key) ? j[key] : preset[key]; };
    WearSettings w;
    w.baseColor = {mt.baseColor.x, mt.baseColor.y, mt.baseColor.z};
    w.roughness = mt.roughness;
    w.metallic = mt.metallic;
    w.curvatureRadius = number(pick("curvatureRadius"), .05f, path + ".curvatureRadius");
    require(w.curvatureRadius > 0 && w.curvatureRadius <= 10, path + ".curvatureRadius must be in (0, 10] m");
    w.noiseFrequency = number(pick("noiseFrequency"), 8, path + ".noiseFrequency");
    w.chipFrequency = number(pick("chipFrequency"), 24, path + ".chipFrequency");
    require(w.noiseFrequency > 0 && w.noiseFrequency <= 1000 && w.chipFrequency > 0 && w.chipFrequency <= 1000,
            path + " noise frequencies must be in (0, 1000]");
    w.seed = int(j.getInt("seed", 0));
    w.edge = layer(j["edge"], preset["edge"], path + ".edge", WearLayer{{.6f, .6f, .62f}, 0, .35f, 1, .4f});
    w.dirt = layer(j["dirt"], preset["dirt"], path + ".dirt", WearLayer{{.2f, .15f, .1f}, 0, .95f, 0, .5f});
    w.chips = layer(j["chips"], preset["chips"], path + ".chips", WearLayer{{.5f, .5f, .52f}, 0, .4f, 1, .5f});
    return w;
}

// 3x3 normal matrix (inverse transpose of the upper 3x3) of a column-major mat4.
struct Frame {
    mat4 m;
    float nm[9];
    explicit Frame(const mat4& world) : m(world) {
        const float* a = world.m;   // column-major: a[c * 4 + r]
        const float m00 = a[0], m10 = a[1], m20 = a[2], m01 = a[4], m11 = a[5], m21 = a[6], m02 = a[8], m12 = a[9], m22 = a[10];
        // cofactor matrix = det * inverse transpose; normalization removes det.
        nm[0] = m11 * m22 - m12 * m21; nm[1] = m12 * m20 - m10 * m22; nm[2] = m10 * m21 - m11 * m20;
        nm[3] = m02 * m21 - m01 * m22; nm[4] = m00 * m22 - m02 * m20; nm[5] = m01 * m20 - m00 * m21;
        nm[6] = m01 * m12 - m02 * m11; nm[7] = m02 * m10 - m00 * m12; nm[8] = m00 * m11 - m01 * m10;
    }
    float3 point(float3 p) const { return m.transformPoint(p); }
    float3 direction(float3 d) const {
        const float* a = m.m;
        return {a[0] * d.x + a[4] * d.y + a[8] * d.z, a[1] * d.x + a[5] * d.y + a[9] * d.z, a[2] * d.x + a[6] * d.y + a[10] * d.z};
    }
    float3 normal(float3 n) const {
        // nm is the cofactor matrix, row-major (nm[r * 3 + c]).
        const float3 r{nm[0] * n.x + nm[1] * n.y + nm[2] * n.z, nm[3] * n.x + nm[4] * n.y + nm[5] * n.z, nm[6] * n.x + nm[7] * n.y + nm[8] * n.z};
        const float l = length(r);
        return l > 1e-20f ? r * (1.f / l) : float3{0, 1, 0};
    }
};

struct Target {
    std::vector<BakeTexel> texels;
    std::vector<uint32_t> slot;   // texel index -> slot in texels (~0 uncovered)
    size_t uvOutside = 0;
};

// Rasterizes target triangles (model vertices [first, first + count) of indices) into texel centres of a size x size
// map; the first triangle to cover a texel keeps it.
Target rasterize(const Model& m, const Primitive& p, const Frame& f, int size) {
    Target t;
    t.slot.assign(size_t(size) * size_t(size), ~0u);
    for (uint32_t k = 0; k + 2 < p.indexCount; k += 3) {
        const ModelVertex* v[3] = {&m.vertices[m.indices[p.firstIndex + k]], &m.vertices[m.indices[p.firstIndex + k + 1]],
                                   &m.vertices[m.indices[p.firstIndex + k + 2]]};
        double x[3], y[3];
        bool outside = false;
        for (int c = 0; c < 3; ++c) {
            outside |= v[c]->uv.x < -1e-4f || v[c]->uv.x > 1.0001f || v[c]->uv.y < -1e-4f || v[c]->uv.y > 1.0001f;
            x[c] = double(v[c]->uv.x) * size - .5;
            y[c] = double(v[c]->uv.y) * size - .5;
        }
        if (outside) { ++t.uvOutside; continue; }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::abs(area) < 1e-12) continue;
        const int x0 = std::max(0, int(std::ceil(std::min({x[0], x[1], x[2]})))), x1 = std::min(size - 1, int(std::floor(std::max({x[0], x[1], x[2]}))));
        const int y0 = std::max(0, int(std::ceil(std::min({y[0], y[1], y[2]})))), y1 = std::min(size - 1, int(std::floor(std::max({y[0], y[1], y[2]}))));
        float3 P[3], N[3], T[3];
        for (int c = 0; c < 3; ++c) {
            P[c] = f.point(v[c]->pos);
            N[c] = f.normal(v[c]->nrm);
            T[c] = f.direction({v[c]->tangent.x, v[c]->tangent.y, v[c]->tangent.z});
        }
        const float hand = v[0]->tangent.w < 0 ? -1.f : 1.f;
        for (int py = y0; py <= y1; ++py)
            for (int px = x0; px <= x1; ++px) {
                const double w0 = ((x[1] - px) * (y[2] - py) - (x[2] - px) * (y[1] - py)) / area;
                const double w1 = ((x[2] - px) * (y[0] - py) - (x[0] - px) * (y[2] - py)) / area;
                const double w2 = 1.0 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const size_t id = size_t(py) * size_t(size) + size_t(px);
                if (t.slot[id] != ~0u) continue;
                const float a = float(w0), b = float(w1), c = float(w2);
                BakeTexel tx;
                tx.pos = bakeF4(P[0] * a + P[1] * b + P[2] * c);
                float3 n = N[0] * a + N[1] * b + N[2] * c;
                n = length(n) > 1e-20f ? normalize(n) : N[0];
                tx.nrm = bakeF4(n);
                tx.tan = bakeF4(T[0] * a + T[1] * b + T[2] * c, hand);
                tx.key = {uint32_t(id), 0, 0, 0};
                t.slot[id] = uint32_t(t.texels.size());
                t.texels.push_back(tx);
            }
    }
    return t;
}

template<class F> void parallel(size_t count, const std::atomic<bool>* cancel, F&& body) {
    const unsigned workers = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::atomic<size_t> next{0};
    auto run = [&] {
        for (;;) {
            if (cancel && cancel->load()) return;
            const size_t begin = next.fetch_add(1024);
            if (begin >= count) return;
            const size_t end = std::min(count, begin + 1024);
            for (size_t i = begin; i < end; ++i) body(i);
        }
    };
    std::vector<std::thread> pool;
    for (unsigned k = 1; k < workers && count > 4096; ++k) pool.emplace_back(run);
    run();
    for (auto& t : pool) t.join();
    if (cancel && cancel->load()) throw std::runtime_error("build cancelled");
}

uint8_t byte(float v) { return uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); }
uint8_t srgbByte(float linear) {
    const float c = std::clamp(linear, 0.f, 1.f);
    return byte(c <= .0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - .055f);
}

// Fills uncovered texels up to `padding` rings from covered ones (mean of covered 8-neighbours); the rest gets `fill`.
void dilate(std::vector<uint8_t>& rgba, std::vector<uint8_t> covered, int size, int padding, std::array<uint8_t, 4> fill) {
    for (int pass = 0; pass < padding; ++pass) {
        std::vector<size_t> grown;
        std::vector<std::array<uint8_t, 4>> values;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const size_t id = size_t(y) * size_t(size) + size_t(x);
                if (covered[id]) continue;
                int sum[4] = {0, 0, 0, 0}, n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int qx = x + dx, qy = y + dy;
                        if ((!dx && !dy) || qx < 0 || qy < 0 || qx >= size || qy >= size) continue;
                        const size_t q = size_t(qy) * size_t(size) + size_t(qx);
                        if (!covered[q]) continue;
                        for (int c = 0; c < 4; ++c) sum[c] += rgba[q * 4 + size_t(c)];
                        ++n;
                    }
                if (!n) continue;
                grown.push_back(id);
                values.push_back({uint8_t((sum[0] + n / 2) / n), uint8_t((sum[1] + n / 2) / n), uint8_t((sum[2] + n / 2) / n), uint8_t((sum[3] + n / 2) / n)});
            }
        if (grown.empty()) break;
        for (size_t k = 0; k < grown.size(); ++k) {
            covered[grown[k]] = 1;
            std::copy(values[k].begin(), values[k].end(), rgba.begin() + long(grown[k] * 4));
        }
    }
    for (size_t id = 0; id < covered.size(); ++id)
        if (!covered[id]) std::copy(fill.begin(), fill.end(), rgba.begin() + long(id * 4));
}

int addImage(Model& m, const std::string& name, int size, std::vector<uint8_t> rgba) {
    Image im;
    im.name = name;
    im.width = size;
    im.height = size;
    im.rgba = std::move(rgba);
    im.repeat = false;
    m.images.push_back(std::move(im));
    return int(m.images.size()) - 1;
}

struct Settings {
    std::string source;
    int resolution = 512, padding = 4;
    uint32_t aoSamples = 24;
    bool normal = true, occlusion = true, curvature = false, lods = false;
    BakeTraceSettings trace;
    bool distanceSet = false, aoDistanceSet = false;
    bool hasWear = false;
    Json wear;
};

Settings settings(const Json& j, const std::string& node) {
    const std::string path = node + ".bake";
    require(j.isObject(), path + " must be an object");
    for (auto& [k, v] : j.members())
        require(k == "source" || k == "resolution" || k == "maps" || k == "distance" || k == "aoSamples" || k == "aoDistance" ||
                    k == "padding" || k == "lods" || k == "wear",
                path + ": unknown key '" + k + "'");
    Settings s;
    s.source = j.getStr("source", node);
    s.resolution = int(j.getInt("resolution", 512));
    require(s.resolution >= 16 && s.resolution <= 2048, path + ".resolution must be 16..2048");
    s.padding = int(j.getInt("padding", 4));
    require(s.padding >= 0 && s.padding <= 64, path + ".padding must be 0..64");
    const int64_t samples = j.getInt("aoSamples", 24);
    require(samples >= 0 && samples <= 256, path + ".aoSamples must be 0..256");
    s.aoSamples = uint32_t(samples);
    if (j.has("maps")) {
        require(j["maps"].isArray() && j["maps"].size() >= 1, path + ".maps must list normal, occlusion and/or curvature");
        s.normal = s.occlusion = false;
        for (auto& v : j["maps"].items()) {
            const auto name = v.str();
            require(name == "normal" || name == "occlusion" || name == "curvature", path + ": unknown map '" + name + "'");
            (name == "normal" ? s.normal : name == "occlusion" ? s.occlusion : s.curvature) = true;
        }
    }
    if (!s.occlusion) s.aoSamples = 0;
    if (j.has("distance")) {
        s.trace.distance = number(j["distance"], .05f, path + ".distance");
        require(s.trace.distance > 0 && s.trace.distance <= 100, path + ".distance must be in (0, 100] m");
        s.distanceSet = true;
    }
    if (j.has("aoDistance")) {
        s.trace.aoDistance = number(j["aoDistance"], .3f, path + ".aoDistance");
        require(s.trace.aoDistance > 0 && s.trace.aoDistance <= 1000, path + ".aoDistance must be in (0, 1000] m");
        s.aoDistanceSet = true;
    }
    s.lods = j.getBool("lods", false);
    s.hasWear = j.has("wear") && !j["wear"].isNull() && !(!j["wear"].isObject() && !j["wear"].isString() && !j["wear"].boolean(true));
    s.wear = j["wear"];
    return s;
}

// One bake of `prim` (the node's mesh or a LOD level) from `source`; returns a report and assigns a new material.
Json bakeTarget(Model& m, const BakeSource& source, const Settings& s, const Frame& frame, int meshIndex, const std::string& label,
                const std::atomic<bool>* cancel) {
    const auto start = std::chrono::steady_clock::now();
    auto& prim = m.meshes[size_t(meshIndex)].primitives[0];
    const Material base = m.materials[size_t(prim.material)];
    const int size = s.resolution;
    Target t = rasterize(m, prim, frame, size);
    std::vector<BakeSample> samples(t.texels.size());
    parallel(t.texels.size(), cancel, [&](size_t i) { samples[i] = bakeTraceTexel(source, t.texels[i], s.trace); });
    std::vector<WearTexel> wear;
    WearSettings ws;
    if (s.hasWear) {
        ws = wearSettings(s.wear, base, label + ".bake.wear");
        wear.resize(samples.size());
        parallel(samples.size(), cancel, [&](size_t i) { wear[i] = bakeWearTexel(samples[i], ws); });
    }
    const size_t texels = size_t(size) * size_t(size);
    std::vector<uint8_t> covered(texels, 0);
    for (size_t id = 0; id < texels; ++id) covered[id] = t.slot[id] != ~0u;
    Material mt = base;
    mt.name = base.name + "." + label;
    auto images = Json::array();
    size_t hits = 0;
    double aoSum = 0;
    for (const auto& r : samples) { hits += r.normal[3] > .5f; aoSum += r.surface[0]; }
    auto each = [&](auto&& texel) {
        std::vector<uint8_t> rgba(texels * 4, 0);
        for (size_t id = 0; id < texels; ++id)
            if (t.slot[id] != ~0u) texel(t.slot[id], &rgba[id * 4]);
        return rgba;
    };
    auto note = [&](int index, const char* map) {
        auto o = Json::object();
        o.set("map", Json::string(map));
        o.set("image", Json::number(int64_t(index)));
        o.set("name", Json::string(m.images[size_t(index)].name));
        images.push(o);
    };
    if (s.normal) {
        auto rgba = each([&](uint32_t k, uint8_t* o) {
            const auto& n = samples[k].normal;
            o[0] = byte(n[0] * .5f + .5f); o[1] = byte(n[1] * .5f + .5f); o[2] = byte(n[2] * .5f + .5f); o[3] = 255;
        });
        dilate(rgba, covered, size, s.padding, {128, 128, 255, 255});
        mt.normalTex = addImage(m, label + "_normal", size, std::move(rgba));
        mt.normalScale = 1;
        note(mt.normalTex, "normal");
    }
    if (s.occlusion || s.hasWear) {
        // ORM: R occlusion, G roughness, B metallic (glTF channels); occlusion-only bakes keep R alone.
        auto rgba = each([&](uint32_t k, uint8_t* o) {
            o[0] = s.occlusion ? byte(samples[k].surface[0]) : 255;
            o[1] = s.hasWear ? byte(wear[k].color[3]) : byte(base.roughness);
            o[2] = s.hasWear ? byte(wear[k].extra[0]) : byte(base.metallic);
            o[3] = 255;
        });
        dilate(rgba, covered, size, s.padding, {255, byte(base.roughness), byte(base.metallic), 255});
        const int orm = addImage(m, label + (s.hasWear ? "_orm" : "_occlusion"), size, std::move(rgba));
        if (s.occlusion) { mt.occlusionTex = orm; mt.occlusionStrength = 1; }
        if (s.hasWear) { mt.mrTex = orm; mt.roughness = 1; mt.metallic = 1; }
        note(orm, s.hasWear ? "orm" : "occlusion");
    }
    if (s.hasWear) {
        auto rgba = each([&](uint32_t k, uint8_t* o) {
            const auto& c = wear[k].color;
            o[0] = srgbByte(c[0]); o[1] = srgbByte(c[1]); o[2] = srgbByte(c[2]); o[3] = byte(base.baseColor.w);
        });
        dilate(rgba, covered, size, s.padding, {srgbByte(base.baseColor.x), srgbByte(base.baseColor.y), srgbByte(base.baseColor.z), byte(base.baseColor.w)});
        mt.baseTex = addImage(m, label + "_color", size, std::move(rgba));
        mt.baseColor = {1, 1, 1, base.baseColor.w};
        note(mt.baseTex, "color");
    }
    if (s.curvature) {
        // Masks for further texturing: R convexity (0.5 flat), G cavity, B edge wear, A dirt (B/A 0 without wear).
        auto rgba = each([&](uint32_t k, uint8_t* o) {
            const float radius = s.hasWear ? ws.curvatureRadius : .05f;
            const float c = std::clamp(samples[k].surface[1] * radius, -1.f, 1.f);
            o[0] = byte(.5f + .5f * c); o[1] = byte(c < 0 ? -c : 0);
            o[2] = s.hasWear ? byte(wear[k].extra[1]) : 0; o[3] = s.hasWear ? byte(wear[k].extra[2]) : 0;
        });
        dilate(rgba, covered, size, s.padding, {128, 0, 0, 0});
        note(addImage(m, label + "_curvature", size, std::move(rgba)), "curvature");
    }
    prim.material = int(m.materials.size());
    m.materials.push_back(mt);
    auto r = Json::object();
    r.set("target", Json::string(label));
    r.set("mesh", Json::number(int64_t(meshIndex)));
    r.set("material", Json::string(mt.name));
    r.set("resolution", Json::number(int64_t(size)));
    r.set("texels", Json::number(int64_t(samples.size())));
    r.set("coverage", Json::number(double(samples.size()) / double(texels), 6));
    r.set("hitRatio", Json::number(samples.empty() ? 0.0 : double(hits) / double(samples.size()), 6));
    r.set("meanOcclusion", Json::number(samples.empty() ? 1.0 : aoSum / double(samples.size()), 6));
    r.set("uvOutsideTriangles", Json::number(int64_t(t.uvOutside)));
    r.set("images", images);
    r.set("milliseconds", Json::number(int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count())));
    return r;
}

} // namespace

Json textureBakeCatalog() {
    auto out = Json::parse(R"J({"key":"bake","maps":["normal","occlusion","curvature"],
 "options":{"source":"node id of the detailed surface (default: the node itself)","resolution":"16..2048 (512)",
  "maps":"default [normal, occlusion]","distance":"search distance along the normal (default 2% of the source size)",
  "aoSamples":"0..256 (24)","aoDistance":"occlusion ray length (default 15% of the source size)","padding":"0..64 texels (4)",
  "lods":"also bake every LOD level with its own material","wear":"preset name or {preset,seed,curvatureRadius,noiseFrequency,chipFrequency,edge,dirt,chips}"},
 "wearLayer":["amount","color","roughness","metallic","width"]})J");
    auto presets = Json::array();
    for (auto& [k, v] : wearPresets().members()) presets.push(Json::string(k));
    out.set("wearPresets", presets);
    return out;
}

Json applyTextureBakes(Model& m, const Json& doc, const std::map<std::string, Mesh>& built, const std::atomic<bool>* cancel) {
    auto reports = Json::array();
    std::map<std::string, int> index;
    for (size_t i = 0; i < doc["nodes"].size(); ++i) index[doc["nodes"][i].getStr("id")] = int(i);
    size_t budget = 0;
    for (size_t i = 0; i < doc["nodes"].size(); ++i) {
        const auto& j = doc["nodes"][i];
        if (!j.has("bake")) continue;
        const auto node = j.getStr("id");
        const Settings s = settings(j["bake"], node);
        require(m.nodes[i].mesh >= 0, node + ".bake: the node must be visible (have geometry and not be construction)");
        require(index.count(s.source) && built.count(s.source), node + ".bake.source: unknown or geometry-less node '" + s.source + "'");
        const Mesh& high = built.at(s.source);
        require(!high.indices.empty() && high.indices.size() / 3 <= 2000000, node + ".bake.source must have 1..2,000,000 triangles");
        // Source in model space (bind pose): own vertex normals for shading, welded curvature for wear.
        const Frame sf(m.bindWorld[size_t(index.at(s.source))]);
        Mesh world = high;
        for (auto& v : world.vertices) { v.pos = sf.point(v.pos); v.nrm = sf.normal(v.nrm); }
        const auto topology = meshTopology(world);
        const auto welded = weldedCurvature(topology);
        std::vector<float3> p(world.vertices.size()), n(world.vertices.size());
        std::vector<float> k(world.vertices.size());
        float3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (size_t v = 0; v < world.vertices.size(); ++v) {
            p[v] = world.vertices[v].pos;
            n[v] = length(world.vertices[v].nrm) > 1e-20f ? normalize(world.vertices[v].nrm) : topology.normals[topology.remap[v]];
            k[v] = welded[topology.remap[v]];
            lo = {std::min(lo.x, p[v].x), std::min(lo.y, p[v].y), std::min(lo.z, p[v].z)};
            hi = {std::max(hi.x, p[v].x), std::max(hi.y, p[v].y), std::max(hi.z, p[v].z)};
        }
        const float diagonal = std::max(1e-4f, length(hi - lo));
        Settings use = s;
        if (!s.distanceSet) use.trace.distance = .02f * diagonal;
        if (!s.aoDistanceSet) use.trace.aoDistance = .15f * diagonal;
        use.trace.eps = 2e-5f * diagonal;
        const BakeSource source = makeBakeSource(p, n, k, world.indices, use.aoSamples);
        const Frame tf(m.bindWorld[i]);
        auto targets = Json::array();
        const int meshIndex = m.nodes[i].mesh;
        std::vector<std::pair<int, std::string>> levels{{meshIndex, node}};
        if (s.lods)
            for (size_t l = 0; l < m.meshes[size_t(meshIndex)].lods.size(); ++l)
                levels.push_back({m.meshes[size_t(meshIndex)].lods[l].mesh, node + "_lod" + std::to_string(l + 1)});
        for (const auto& [mesh, label] : levels) {
            budget += size_t(s.resolution) * size_t(s.resolution);
            require(budget <= size_t(16) << 20, "texture bake budget exceeded (16 Mi texels per document)");
            targets.push(bakeTarget(m, source, use, tf, mesh, label, cancel));
        }
        auto r = Json::object();
        r.set("node", Json::string(node));
        r.set("source", Json::string(s.source));
        r.set("sourceTriangles", Json::number(int64_t(source.tris.size())));
        r.set("distance", Json::number(double(use.trace.distance), 6));
        r.set("aoDistance", Json::number(double(use.trace.aoDistance), 6));
        r.set("aoSamples", Json::number(int64_t(use.aoSamples)));
        r.set("wear", Json::fromBool(s.hasWear));
        r.set("targets", targets);
        reports.push(r);
    }
    return reports;
}

} // namespace aiverse::modeling

namespace aiverse::modeling {
int furMaterial(Model& model, int base, const Json& spec, FurBuild& state, const std::atomic<bool>* cancel) {
    require(spec.isObject(), "fur must be an object");
    for (const auto& [key, value] : spec.members()) {
        require(key == "size" || key == "columns" || key == "rows" || key == "seed" || key == "density" ||
                key == "comb" || key == "variation" || key == "relief" || key == "tufts" || key == "length" ||
                key == "radius" || key == "flow" || key == "repeat" || key == "select" ||
                key == "style" || key == "taper" || key == "lay" || key == "along" || key == "fade" ||
                key == "softness" || key == "clump" || key == "exposure" || key == "guard" || key == "lockWidth" ||
                key == "splitTips" || key == "occlusion" || key == "shadowDiffusion", "unknown fur field '" + key + "'");
    }
    auto integer = [&](const char* key, uint32_t fallback) {
        const auto& v = spec[key];
        if (!spec.has(key)) return fallback;
        require(v.isNumber() && v.toDouble() >= 0 && v.toDouble() <= 1000000 && std::floor(v.toDouble()) == v.toDouble(),
                std::string("fur.") + key + " must be an integer in [0,1000000]");
        return uint32_t(v.toDouble());
    };
    FurTile t;
    const auto style = spec.getStr("style", "short");
    require((!spec.has("style") || spec["style"].isString()) &&
            (style == "short" || style == "natural" || style == "spotted" || style == "wavy"), "invalid fur.style");
    t.style = style == "short" ? 0 : style == "natural" ? 1 : style == "spotted" ? 2 : 3;
    t.size = integer("size", t.size);
    t.columns = integer("columns", std::min(t.size / 4, 96u));
    t.rows = integer("rows", std::max(3u, t.columns * 3 / 16));
    t.seed = integer("seed", t.seed);
    t.density = unit(spec["density"], t.density, "fur.density");
    t.comb = number(spec["comb"], t.comb, "fur.comb");
    t.variation = unit(spec["variation"], t.variation, "fur.variation");
    const float relief = unit(spec["relief"], .55f, "fur.relief");
    t.occlusion = unit(spec["occlusion"], 0, "fur.occlusion");
    const float exposure = number(spec["exposure"], 0, "fur.exposure");
    require(exposure >= -2 && exposure <= 2, "fur.exposure must be in [-2,2]");
    const float gain = std::exp2(exposure);
    require(validFurTile(t), "fur requires size 64/128/256/512, columns 8..size/2, rows 2..size/4 and comb -1..1");
    Material mt = model.materials.at(size_t(base));
    require(mt.alpha == AlphaMode::Opaque && mt.thinTransmission == 0, "fur needs an opaque material");
    // A receiver radius changes the material, never the shared baked tiles.
    mt.shadowDiffusion = unit(spec["shadowDiffusion"], mt.shadowDiffusion, "fur.shadowDiffusion");
    // Include nonzero exposure in the colour key. Clump and tuft budgets share the tile.
    auto pattern = Json::object();
    for (auto key : {"size", "columns", "rows", "seed", "density", "comb", "variation", "relief", "style"})
        if (spec.has(key)) pattern.set(key, spec[key]);
    if (t.occlusion != 0 && t.style > 0) pattern.set("occlusion", Json::number(double(t.occlusion)));
    if (exposure != 0) pattern.set("exposure", Json::number(double(exposure)));
    const std::string key = pattern.dump(-1);
    auto found = state.tiles.find(key);
    if (found == state.tiles.end()) {
        const size_t count = size_t(t.size) * t.size;
        state.texels += count;
        require(state.texels <= 1048576, "fur tile budget exceeded (1 Mi texels)");
        std::vector<uint8_t> color(count * 4, 255), normal(relief > 0 ? count * 4 : 0, 255);
        parallel(count, cancel, [&](size_t i) {
            const auto s = furTexel(t, uint32_t(i));
            // GPU-TWIN: exempt — output encoding after the shared linear FUR resolve.
            // Preserve black and white, rolling off highlights before sRGB quantization.
            const float tone = s.tone * gain / (1.f + (gain-1.f)*s.tone);
            color[i*4] = color[i*4+1] = color[i*4+2] = srgbByte(tone);
            if (relief > 0) {
                const auto n = normalize(float3{relief * s.slopeX, relief * s.slopeY, 1});
                normal[i*4] = byte(.5f + .5f * n.x);
                normal[i*4+1] = byte(.5f + .5f * n.y);
                normal[i*4+2] = byte(.5f + .5f * n.z);
            }
        });
        const auto label = "fur_" + std::to_string(state.tiles.size());
        const int c = addImage(model, label + "_color", int(t.size), std::move(color));
        const int n = relief > 0 ? addImage(model, label + "_normal", int(t.size), std::move(normal)) : -1;
        model.images[size_t(c)].repeat = true;
        if (n >= 0) model.images[size_t(n)].repeat = true;
        found = state.tiles.emplace(key, std::make_pair(c, n)).first;
    }
    mt.baseTex = found->second.first;
    mt.normalTex = found->second.second;
    mt.normalScale = 1;
    mt.vertexColors = true;
    mt.name += ".fur" + std::to_string(mt.baseTex);
    for (size_t i = 0; i < model.materials.size(); ++i)
        if (model.materials[i].name == mt.name && model.materials[i].baseTex == mt.baseTex &&
            model.materials[i].shadowDiffusion == mt.shadowDiffusion) return int(i);
    model.materials.push_back(std::move(mt));
    return int(model.materials.size()) - 1;
}
} // namespace aiverse::modeling
