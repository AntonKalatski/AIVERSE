// Modeling library: texture baking (docs/modeling.md, "Texture baking", 4.1.0).
// Header-only CPU references of the per-texel bake kernels, shared line by line with their GPU twins
// (GpuTextureBake.h, Vulkan / GLES 3.1 / Metal from one body):
//  - trace: a texel of the target (simplified / LOD) surface casts one cage ray from `distance` outside along its normal
//    back through the surface (2 x distance) against the detailed source surface (object-median FloatBoxHierarchy, the
//    GPU layout), takes the first source triangle that faces the ray (by its vertex normals) and returns
//    the source normal in the target's tangent frame, the interpolated source curvature and hemisphere ambient
//    occlusion (precomputed cosine directions, per-texel rotation from an integer hash: no trigonometry on the GPU);
//  - wear: base colour / roughness / metallic with edge wear (convex curvature), dirt (occlusion + cavity) and chips
//    (convex curvature + integer value noise, the same lattice as the displace modifier), plus the masks.
// Setup and post passes (UV rasterization of target triangles into texels, welded vertex curvature of the source,
// seam dilation, 8-bit encoding) are linear passes in TextureBake.cpp.
// Check: Tolerance (baked texture data, not simulation state), statistical like the light baker: grazing rays can hit
// a neighbouring triangle under float contraction; see GpuTextureBake.h for the stated bounds.
#pragma once
#include "MeshOps.h"
#include "engine/spatial/FloatBoxHierarchy.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::modeling {

// Source triangle in hierarchy order: v0, edges, vertex normals, unit face normal, vertex curvature (1/m) in curv.xyz.
struct alignas(16) BakeTri {
    std::array<float, 4> v0{}, e1{}, e2{}, n0{}, n1{}, n2{}, fn{}, curv{};
};
// Target texel: interpolated position, unit normal, tangent (w handedness); key.x = texel index y * width + x.
struct alignas(16) BakeTexel {
    std::array<float, 4> pos{}, nrm{}, tan{};
    std::array<uint32_t, 4> key{};
};
// normal: tangent-space source normal (unit), w = 1 hit / 0 miss; surface: x occlusion (1 open .. 0 closed),
// y curvature (1/m), z signed height of the source above the target along the target normal; position: source point xyz.
struct alignas(16) BakeSample {
    std::array<float, 4> normal{}, surface{}, position{};
};
static_assert(sizeof(BakeTri) == 128 && sizeof(BakeTexel) == 64 && sizeof(BakeSample) == 48);

struct BakeTraceSettings {
    float distance = .05f;    // cage: search this far outside and inside the target along its normal (m)
    float aoDistance = .3f;   // occlusion ray length (m)
    float eps = 1e-5f;        // occlusion ray origin offset along the source face normal (m)
};
inline constexpr uint32_t kBakeRotations = 64;

// Source surface prepared for tracing (same arrays are uploaded to the GPU).
struct BakeSource {
    std::vector<spatial::GpuBoxNode> nodes;
    std::vector<BakeTri> tris;                          // hierarchy order
    std::vector<std::array<float, 4>> directions;       // cosine hemisphere, local frame (z = normal)
    std::vector<std::array<float, 4>> rotations;        // kBakeRotations (cos, sin) about the normal
};

inline std::array<float, 4> bakeF4(render::float3 v, float w = 0) { return {v.x, v.y, v.z, w}; }
inline float bakeRadicalInverse(uint32_t i) {
    i = (i << 16u) | (i >> 16u);
    i = ((i & 0x55555555u) << 1u) | ((i & 0xAAAAAAAAu) >> 1u);
    i = ((i & 0x33333333u) << 2u) | ((i & 0xCCCCCCCCu) >> 2u);
    i = ((i & 0x0F0F0F0Fu) << 4u) | ((i & 0xF0F0F0F0u) >> 4u);
    i = ((i & 0x00FF00FFu) << 8u) | ((i & 0xFF00FF00u) >> 8u);
    return float(double(i) * 2.3283064365386963e-10);
}
// positions / normals / curvature per vertex (model space) and triangle indices.
inline BakeSource makeBakeSource(const std::vector<render::float3>& p, const std::vector<render::float3>& n, const std::vector<float>& curvature,
                                 const std::vector<uint32_t>& indices, uint32_t aoSamples) {
    BakeSource s;
    std::vector<std::array<float, 6>> boxes;
    std::vector<BakeTri> raw;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
        const auto e1 = p[b] - p[a], e2 = p[c] - p[a];
        const auto fc = render::cross(e1, e2);
        const float fl = render::length(fc);
        if (!(fl > 1e-20f)) continue;
        BakeTri t;
        t.v0 = bakeF4(p[a]); t.e1 = bakeF4(e1); t.e2 = bakeF4(e2);
        t.n0 = bakeF4(n[a]); t.n1 = bakeF4(n[b]); t.n2 = bakeF4(n[c]);
        t.fn = bakeF4(fc * (1.f / fl));
        t.curv = {curvature[a], curvature[b], curvature[c], 0};
        raw.push_back(t);
        std::array<float, 6> box{};
        for (int k = 0; k < 3; ++k) {
            const float va = k == 0 ? p[a].x : k == 1 ? p[a].y : p[a].z, vb = k == 0 ? p[b].x : k == 1 ? p[b].y : p[b].z,
                        vc = k == 0 ? p[c].x : k == 1 ? p[c].y : p[c].z;
            box[size_t(k)] = std::min({va, vb, vc});
            box[size_t(k) + 3] = std::max({va, vb, vc});
        }
        boxes.push_back(box);
    }
    spatial::FloatBoxHierarchy h;
    h.build(boxes, 4);
    s.nodes = h.nodes;
    s.tris.reserve(raw.size());
    for (uint32_t k : h.order) s.tris.push_back(raw[k]);
    for (uint32_t i = 0; i < aoSamples; ++i) {
        const double u1 = (double(i) + .5) / double(aoSamples), u2 = double(bakeRadicalInverse(i));
        const double r = std::sqrt(u1), phi = 6.283185307179586 * u2;
        s.directions.push_back({float(r * std::cos(phi)), float(r * std::sin(phi)), float(std::sqrt(std::max(0.0, 1.0 - u1))), 0});
    }
    for (uint32_t k = 0; k < kBakeRotations; ++k) {
        const double a = 6.283185307179586 * double(k) / double(kBakeRotations);
        s.rotations.push_back({float(std::cos(a)), float(std::sin(a)), 0, 0});
    }
    return s;
}

// ---- Per-texel trace (mirrors gpu_texture_bake_detail::kTrace) ----
namespace bake_detail {
struct V3 { float x, y, z; };
inline V3 v3(const std::array<float, 4>& a) { return {a[0], a[1], a[2]}; }
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float comp(V3 a, int k) { return k == 0 ? a.x : k == 1 ? a.y : a.z; }
inline V3 normalize(V3 a) { const float l = std::sqrt(dot(a, a)); return l > 1e-8f ? a * (1.f / l) : V3{0, 0, 1}; }
inline uint32_t hash(uint32_t x) {
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu; x ^= x >> 16u;
    return x;
}
struct Hit { float t = 0, u = 0, v = 0; uint32_t tri = 0xffffffffu; };
// Closest hit (or any hit) in (tmin, tmax): stack traversal, left child on top, Möller–Trumbore. front: only
// triangles whose summed vertex normals face the ray (dot < 0).
inline bool trace(const BakeSource& s, V3 org, V3 dir, float tmin, float tmax, bool any, bool front, Hit& hit) {
    hit = Hit{};
    if (s.nodes.empty()) return false;
    const V3 inv{1.f / (std::abs(dir.x) > 1e-12f ? dir.x : 1e-12f), 1.f / (std::abs(dir.y) > 1e-12f ? dir.y : 1e-12f),
                 1.f / (std::abs(dir.z) > 1e-12f ? dir.z : 1e-12f)};
    uint32_t stack[64];
    int sp = 1;
    stack[0] = 0;
    bool found = false;
    float best = tmax;
    while (sp > 0) {
        --sp;
        const auto& n = s.nodes[stack[sp]];
        float lo = 0, hi = best;
        for (int a = 0; a < 3; ++a) {
            float ta = (n.lo[size_t(a)] - comp(org, a)) * comp(inv, a), tb = (n.hi[size_t(a)] - comp(org, a)) * comp(inv, a);
            if (ta > tb) std::swap(ta, tb);
            lo = std::max(lo, ta);
            hi = std::min(hi, tb * 1.0000004f);
        }
        if (!(lo <= hi)) continue;
        if (n.info[2] == spatial::FloatBoxHierarchy::kLeaf) {
            for (uint32_t j = n.info[0]; j < n.info[0] + n.info[1]; ++j) {
                const auto& t = s.tris[j];
                if (front && dot(v3(t.n0) + v3(t.n1) + v3(t.n2), dir) >= 0.f) continue;
                const V3 e1 = v3(t.e1), e2 = v3(t.e2);
                const V3 pv = cross(dir, e2);
                const float det = dot(e1, pv);
                if (std::abs(det) < 1e-12f) continue;
                const float id = 1.f / det;
                const V3 sv = org - v3(t.v0);
                const float u = dot(sv, pv) * id;
                if (u < 0.f || u > 1.f) continue;
                const V3 q = cross(sv, e1);
                const float v = dot(dir, q) * id;
                if (v < 0.f || u + v > 1.f) continue;
                const float tt = dot(e2, q) * id;
                if (tt <= tmin || tt >= best) continue;
                if (any) return true;
                best = tt; found = true; hit = {tt, u, v, j};
            }
            continue;
        }
        if (sp > 62) continue;
        stack[sp] = n.info[3];
        stack[sp + 1] = n.info[2];
        sp += 2;
    }
    return found;
}
inline void basis(V3 n, V3& t, V3& b) {
    const float s = n.z >= 0.f ? 1.f : -1.f, a = -1.f / (s + n.z), bb = n.x * n.y * a;
    t = {1.f + s * n.x * n.x * a, s * bb, -s * n.x};
    b = {bb, s + n.y * n.y * a, -n.y};
}
} // namespace bake_detail

inline BakeSample bakeTraceTexel(const BakeSource& s, const BakeTexel& tx, const BakeTraceSettings& o) {
    using namespace bake_detail;
    const V3 P = v3(tx.pos), N = v3(tx.nrm);
    const V3 C = P + N * o.distance, dir = N * -1.f;
    Hit h;
    const bool f = trace(s, C, dir, 0.f, o.distance * 2.f, false, true, h);
    V3 H = P, nh = N, ng = N;
    float curv = 0, sd = 0;
    if (f) {
        const auto& t = s.tris[h.tri];
        const float w = 1.f - h.u - h.v;
        H = C + dir * h.t;
        nh = normalize(v3(t.n0) * w + v3(t.n1) * h.u + v3(t.n2) * h.v);
        curv = t.curv[0] * w + t.curv[1] * h.u + t.curv[2] * h.v;
        sd = o.distance - h.t;
        ng = v3(t.fn) * (dot(v3(t.fn), nh) < 0.f ? -1.f : 1.f);
    }
    const V3 T = normalize(v3(tx.tan) - N * dot(N, v3(tx.tan)));
    const V3 B = cross(N, T) * (tx.tan[3] < 0.f ? -1.f : 1.f);
    const V3 ts = normalize(V3{dot(nh, T), dot(nh, B), dot(nh, N)});
    float ao = 1;
    const uint32_t count = uint32_t(s.directions.size());
    if (count && f) {   // a miss has no source surface: occlusion stays 1 (open)
        const V3 O = H + ng * o.eps;
        V3 bt, bb;
        basis(nh, bt, bb);
        const auto& rot = s.rotations[hash(tx.key[0]) % kBakeRotations];
        uint32_t valid = 0, occluded = 0;
        for (uint32_t k = 0; k < count; ++k) {
            const auto& l = s.directions[k];
            const float x = l[0] * rot[0] - l[1] * rot[1], y = l[0] * rot[1] + l[1] * rot[0];
            const V3 d = bt * x + bb * y + nh * l[2];
            if (dot(d, ng) <= 0.f) continue;
            ++valid;
            Hit any;
            if (trace(s, O, d, 0.f, o.aoDistance, true, false, any)) ++occluded;
        }
        if (valid) ao = 1.f - float(occluded) / float(valid);
    }
    BakeSample r;
    r.normal = {ts.x, ts.y, ts.z, f ? 1.f : 0.f};
    r.surface = {ao, curv, sd, 0};
    r.position = {H.x, H.y, H.z, 0};
    return r;
}

// ---- Wear (mirrors gpu_texture_bake_detail::kWear) ----
struct WearLayer {
    render::float3 color{};
    float amount = 0, roughness = .5f, metallic = 0;
    float width = .5f;   // edge: fraction of the convexity range that wears (0..1]
};
struct WearSettings {
    render::float3 baseColor{.8f, .8f, .8f};   // linear
    float roughness = .7f, metallic = 0;
    float curvatureRadius = .05f;   // curvature 1 / radius maps to full convexity (m)
    float noiseFrequency = 8, chipFrequency = 24;
    int seed = 0;
    WearLayer edge, dirt, chips;
};
// color: linear rgb + roughness; extra: metallic, edge mask, dirt mask, chip mask.
struct alignas(16) WearTexel {
    std::array<float, 4> color{}, extra{};
};
static_assert(sizeof(WearTexel) == 32);

namespace bake_detail {
inline float smooth01(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return t * t * (3.f - 2.f * t);
}
inline float clamp01(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
// Two octaves of the displace modifier's lattice noise mapped to 0..1 (0.5 out of range).
inline float wearNoise(V3 p, float frequency, int seed) {
    const auto d = displacement(DisplaceOptions{true, 1.f, frequency, seed, 2}, render::float3{p.x, p.y, p.z});
    if (!d) return .5f;
    const float v = *d < -1.f ? -1.f : (*d > 1.f ? 1.f : *d);
    return .5f + .5f * v;
}
} // namespace bake_detail

inline WearTexel bakeWearTexel(const BakeSample& sample, const WearSettings& o) {
    using namespace bake_detail;
    const V3 H = v3(sample.position);
    const float ao = sample.surface[0];
    float c = sample.surface[1] * o.curvatureRadius;
    c = c < -1.f ? -1.f : (c > 1.f ? 1.f : c);
    const float n1 = wearNoise(H, o.noiseFrequency, o.seed);
    const float n2 = wearNoise(H, o.noiseFrequency * 1.7f, o.seed + 11);
    const float n3 = wearNoise(H, o.chipFrequency, o.seed + 23);
    const float edge = clamp01(o.edge.amount * smooth01(1.f - o.edge.width, 1.f, c) * (.5f + .5f * n1));
    const float cavity = c < 0.f ? -c : 0.f;
    const float dirt = clamp01(o.dirt.amount * ((1.f - ao) + cavity) * (.6f + .4f * n2));
    const float chip = (o.chips.amount > 0.f && c > .1f && n3 > 1.f - o.chips.amount * smooth01(.1f, 1.f, c)) ? 1.f : 0.f;
    float r = o.baseColor.x, g = o.baseColor.y, b = o.baseColor.z, rough = o.roughness, metal = o.metallic;
    r = mixf(r, o.edge.color.x, edge); g = mixf(g, o.edge.color.y, edge); b = mixf(b, o.edge.color.z, edge);
    rough = mixf(rough, o.edge.roughness, edge); metal = mixf(metal, o.edge.metallic, edge);
    r = mixf(r, o.chips.color.x, chip); g = mixf(g, o.chips.color.y, chip); b = mixf(b, o.chips.color.z, chip);
    rough = mixf(rough, o.chips.roughness, chip); metal = mixf(metal, o.chips.metallic, chip);
    r = mixf(r, o.dirt.color.x, dirt); g = mixf(g, o.dirt.color.y, dirt); b = mixf(b, o.dirt.color.z, dirt);
    rough = mixf(rough, o.dirt.roughness, dirt); metal = metal * (1.f - dirt);
    WearTexel w;
    w.color = {r, g, b, rough};
    w.extra = {metal, edge, dirt, chip};
    return w;
}

// Welded vertex mean curvature (1/m) of a source mesh: k_i = sum_j 2 n_i.(p_i - p_j) / sum_j |p_i - p_j|^2 over the
// welded neighbours (positive convex, negative concave; a sphere of radius r gives 1 / r). The ratio of sums keeps
// tiny edges of extracted surfaces from dominating.
inline std::vector<float> weldedCurvature(const MeshTopology& t) {
    std::vector<float> k(t.positions.size(), 0.f);
    for (size_t u = 0; u < t.positions.size(); ++u) {
        const uint32_t b = t.offsets[u], e = t.offsets[u + 1];
        if (b == e) continue;
        double num = 0, den = 0;
        for (uint32_t j = b; j < e; ++j) {
            const auto d = t.positions[u] - t.positions[t.neighbors[j]];
            num += 2.0 * double(render::dot(t.normals[u], d));
            den += double(render::dot(d, d));
        }
        k[u] = den > 1e-24 ? float(num / den) : 0.f;
    }
    return k;
}

} // namespace aiverse::modeling
