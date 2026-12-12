// Terrain brushes: the shared CPU reference of the height and material brushes that every host uses
// (Studio Scene brush, editor ops / MCP terrain_sculpt and terrain_paint_material, LivePatch terrain edits in
// MARKUP on pause). It works on a plain height grid (int16, 1/16 world units per step, k samples per
// world unit) and an RGBA8 splat grid of the same size; the caller owns the storage and the undo snapshot.
//
// Moved verbatim from apps/editor/core/TerrainDetailOps.cpp (detail sculpt and splat paint): same float operation
// order, so the editor's results are unchanged (tests/terrain_brush_test.cpp keeps a frozen copy of the old code).
// GPU twin: engine/world/GpuTerrainBrush.h (catalog rows world.terrain_sculpt / world.terrain_splat, Tolerance:
// authoring data, at most one height step (1/16 unit) and one splat step (1/255) per sample).
//
// Header-only: the GPU parity runners link no engine library.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::world::terrain_brush {

enum class Op : uint8_t { Raise, Lower, Smooth, Flatten, Noise, Set, Erode, Stamp };

inline bool parseOp(const std::string& s, Op& out) {
    static const std::pair<const char*, Op> names[] = {{"raise", Op::Raise}, {"lower", Op::Lower},   {"smooth", Op::Smooth},
                                                       {"flatten", Op::Flatten}, {"noise", Op::Noise}, {"set", Op::Set},
                                                       {"erode", Op::Erode}, {"stamp", Op::Stamp}};
    for (const auto& [n, o] : names)
        if (s == n) { out = o; return true; }
    return false;
}
inline const char* opName(Op o) {
    switch (o) {
        case Op::Raise: return "raise";
        case Op::Lower: return "lower";
        case Op::Smooth: return "smooth";
        case Op::Flatten: return "flatten";
        case Op::Noise: return "noise";
        case Op::Set: return "set";
        case Op::Erode: return "erode";
        case Op::Stamp: return "stamp";
    }
    return "raise";
}

// Height grid view: sw x sh samples, row-major, k samples per world unit (sample i sits at x = i / k).
struct HeightGrid {
    int16_t* samples = nullptr;
    int sw = 0, sh = 0, k = 1;
    bool valid() const { return samples && sw > 0 && sh > 0 && k > 0; }
};
// RGBA8 weights of material layers 0..3 per sample (4 bytes per sample), same layout as HeightGrid.
struct SplatGrid {
    uint8_t* rgba = nullptr;
    int sw = 0, sh = 0, k = 1;
    bool valid() const { return rgba && sw > 0 && sh > 0 && k > 0; }
};
// A stamp image (0..1 heights), stampW x stampH, row-major.
struct Stamp {
    const float* v = nullptr;
    int w = 0, h = 0;
    bool valid() const { return v && w >= 2 && h >= 2; }
};

// One dab. x, z: centre in world units; radius in world units; strength: raise / lower / noise / stamp in world
// units, set = target height, smooth / flatten / erode 0..1; hardness 0..1 = flat core of the falloff;
// angle: stamp rotation in radians.
struct Dab {
    Op op = Op::Raise;
    float x = 0, z = 0, radius = 1, strength = 1, hardness = 0, angle = 0;
    uint32_t seed = 1;
};
// Touched sample rect, inclusive; empty when i1 < i0.
struct Rect {
    int i0 = 0, j0 = 0, i1 = -1, j1 = -1;
    bool empty() const { return i1 < i0 || j1 < j0; }
};

namespace detail {
inline uint32_t hashI(int x, int y, uint32_t s) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float vnoise(float x, float y, uint32_t s) {
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    float fx = x - float(xi), fy = y - float(yi);
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    auto v = [&](int a, int b) { return float(hashI(a, b, s) & 0xffff) * (2.0f / 65535.0f) - 1.0f; };
    const float a = v(xi, yi) + (v(xi + 1, yi) - v(xi, yi)) * fx, b = v(xi, yi + 1) + (v(xi + 1, yi + 1) - v(xi, yi + 1)) * fx;
    return a + (b - a) * fy;
}
inline int16_t q16(float h) { return int16_t(std::clamp(std::lround(h * 16.0f), -32768l, 32767l)); }
inline float f16(int16_t v) { return float(v) / 16.0f; }
} // namespace detail

// Samples a dab can touch (clamped to the grid); the GPU twin dispatches over the same rect.
inline Rect dabRect(const HeightGrid& g, float x, float z, float radius) {
    const float rs = std::max(radius, 0.25f) * float(g.k);
    const float cx = x * float(g.k), cz = z * float(g.k);
    Rect r;
    r.i0 = std::max(0, int(std::floor(cx - rs))); r.i1 = std::min(g.sw - 1, int(std::ceil(cx + rs)));
    r.j0 = std::max(0, int(std::floor(cz - rs))); r.j1 = std::min(g.sh - 1, int(std::ceil(cz + rs)));
    return r;
}

// Falloff: 1 inside hardness * radius, smooth to 0 at the rim. dd and rs in samples.
inline float falloff(float dd, float rs, float hardness) {
    const float t = std::clamp((1.0f - dd / rs) / std::max(1.0f - hardness, 0.01f), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// Flatten target: falloff-weighted mean height under the brush (row-major order), world units.
inline float flattenTarget(const HeightGrid& g, const Dab& d) {
    const Rect r = dabRect(g, d.x, d.z, d.radius);
    const float rs = std::max(d.radius, 0.25f) * float(g.k);
    const float cx = d.x * float(g.k), cz = d.z * float(g.k);
    float target = 0, wsum = 0;
    for (int j = r.j0; j <= r.j1; ++j)
        for (int i = r.i0; i <= r.i1; ++i) {
            const float dd = std::hypot(float(i) - cx, float(j) - cz);
            if (dd > rs) continue;
            const float w = falloff(dd, rs, d.hardness);
            target += detail::f16(g.samples[size_t(j) * size_t(g.sw) + size_t(i)]) * w; wsum += w;
        }
    return wsum > 0 ? target / wsum : 0;
}

// One dab in place. Smooth / erode read a snapshot of the rect taken before the dab. Returns the touched rect.
inline Rect applyDab(HeightGrid g, const Dab& d, const Stamp* stamp = nullptr) {
    if (!g.valid()) return {};
    const int k = g.k, SW = g.sw, SH = g.sh;
    const float radius = d.radius, strength = d.strength, hardness = d.hardness;
    const float rs = std::max(radius, 0.25f) * float(k);      // radius in samples
    const float cx = d.x * float(k), cz = d.z * float(k);
    const Rect r = dabRect(g, d.x, d.z, d.radius);
    if (r.empty()) return r;
    auto at = [&](int i, int j) -> int16_t& { return g.samples[size_t(std::clamp(j, 0, SH - 1)) * size_t(SW) + size_t(std::clamp(i, 0, SW - 1))]; };
    using detail::f16;
    const float target = d.op == Op::Flatten ? flattenTarget(g, d) : 0.0f;
    // snapshot (with a margin) for smooth / erode
    const int m = d.op == Op::Erode ? 2 : 1, RW = r.i1 - r.i0 + 1 + 2 * m, RH = r.j1 - r.j0 + 1 + 2 * m;
    std::vector<float> snap;
    if (d.op == Op::Smooth || d.op == Op::Erode) {
        snap.resize(size_t(RW) * size_t(RH));
        for (int j = 0; j < RH; ++j) for (int i = 0; i < RW; ++i) snap[size_t(j) * size_t(RW) + size_t(i)] = f16(at(r.i0 - m + i, r.j0 - m + j));
    }
    auto sn = [&](int i, int j) { return snap[size_t(j - r.j0 + m) * size_t(RW) + size_t(i - r.i0 + m)]; };
    const float ca = std::cos(d.angle), sa = std::sin(d.angle);
    const float inv = 1.0f / float(k);
    const bool hasStamp = stamp && stamp->valid();
    for (int j = r.j0; j <= r.j1; ++j)
        for (int i = r.i0; i <= r.i1; ++i) {
            const float dd = std::hypot(float(i) - cx, float(j) - cz);
            if (dd > rs) continue;
            const float f = falloff(dd, rs, hardness);
            float h = f16(at(i, j));
            const float wx = float(i) * inv, wz = float(j) * inv;
            switch (d.op) {
                case Op::Raise: h += strength * f; break;
                case Op::Lower: h -= strength * f; break;
                case Op::Set: h += (strength - h) * f; break;
                case Op::Flatten: h += (target - h) * f * std::clamp(strength, 0.0f, 1.0f); break;
                case Op::Noise: {
                    // ridged + smooth noise at two scales relative to the brush (small forms)
                    const float s1 = 3.0f / std::max(radius, 0.5f);
                    const float n = detail::vnoise(wx * s1, wz * s1, d.seed) * 0.6f + detail::vnoise(wx * s1 * 3.1f, wz * s1 * 3.1f, d.seed + 5) * 0.3f +
                                    (1.0f - std::fabs(detail::vnoise(wx * s1 * 7.3f, wz * s1 * 7.3f, d.seed + 9))) * 0.1f;
                    h += strength * f * n;
                    break;
                }
                case Op::Smooth: {
                    float s = 0;
                    for (int b = -1; b <= 1; ++b) for (int a = -1; a <= 1; ++a) s += sn(std::clamp(i + a, r.i0 - 1, r.i1 + 1), std::clamp(j + b, r.j0 - 1, r.j1 + 1));
                    h += (s / 9.0f - h) * f * std::clamp(strength, 0.0f, 1.0f);
                    break;
                }
                case Op::Erode: {
                    // thermal erosion: material slides to lower neighbours steeper than the talus,
                    // carving gullies on slopes and depositing at their feet
                    const float talus = 0.6f * inv;   // rise per sample
                    float out = 0;
                    for (auto [a, b] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                        const float dh = h - sn(std::clamp(i + a, r.i0 - m, r.i1 + m), std::clamp(j + b, r.j0 - m, r.j1 + m));
                        if (dh > talus) out -= (dh - talus) * 0.25f;
                        const float uh = sn(std::clamp(i + a, r.i0 - m, r.i1 + m), std::clamp(j + b, r.j0 - m, r.j1 + m)) - h;
                        if (uh > talus) out += (uh - talus) * 0.2f;
                    }
                    // a little noise so the gullies branch
                    out *= 1.0f + 0.5f * detail::vnoise(wx * 4.0f, wz * 4.0f, d.seed + 17);
                    h += out * f * std::clamp(strength, 0.0f, 1.0f);
                    break;
                }
                case Op::Stamp: {
                    if (!hasStamp) break;
                    // brush image (0..1) rotated and scaled to the brush diameter, added as height
                    const int stampW = stamp->w, stampH = stamp->h;
                    const float u = (float(i) - cx) / rs, v = (float(j) - cz) / rs;
                    const float su = (ca * u - sa * v) * 0.5f + 0.5f, sv = (sa * u + ca * v) * 0.5f + 0.5f;
                    if (su < 0 || sv < 0 || su > 1 || sv > 1) break;
                    const float px = su * float(stampW - 1), py = sv * float(stampH - 1);
                    const int a0 = int(px), b0 = int(py), a1 = std::min(a0 + 1, stampW - 1), b1 = std::min(b0 + 1, stampH - 1);
                    const float fx = px - float(a0), fy = py - float(b0);
                    auto S = [&](int a, int b) { return stamp->v[size_t(b) * size_t(stampW) + size_t(a)]; };
                    const float sv2 = (S(a0, b0) * (1 - fx) + S(a1, b0) * fx) * (1 - fy) + (S(a0, b1) * (1 - fx) + S(a1, b1) * fx) * fy;
                    h += strength * sv2 * std::min(1.0f, f * 4.0f);
                    break;
                }
            }
            at(i, j) = detail::q16(h);
        }
    return r;
}

// Built-in stamp brushes (0..1, 64x64): crater, mesa, dunes, rocks (any other name).
inline constexpr int kBuiltinStampSize = 64;
inline bool builtinStampName(const std::string& n) { return n == "crater" || n == "mesa" || n == "dunes" || n == "rocks"; }
inline std::vector<float> builtinStamp(const std::string& name, uint32_t seed) {
    const int N = kBuiltinStampSize;
    std::vector<float> s(size_t(N * N));
    using detail::vnoise;
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const float u = (float(x) + 0.5f) / float(N) * 2 - 1, v = (float(y) + 0.5f) / float(N) * 2 - 1, r = std::sqrt(u * u + v * v);
            float h = 0;
            if (name == "crater") h = r < 1 ? (r < 0.7f ? -0.6f * (1 - (r / 0.7f) * (r / 0.7f)) : 0.35f * std::sin((r - 0.7f) / 0.3f * 3.14159f)) : 0;
            else if (name == "mesa") h = r < 1 ? std::clamp((0.85f - r) * 6.0f, 0.0f, 1.0f) : 0;
            else if (name == "dunes") h = r < 1 ? (0.5f + 0.5f * std::sin(u * 9.0f + vnoise(u * 2, v * 2, seed) * 2.0f)) * (1 - r) : 0;
            else h = r < 1 ? std::max(0.0f, vnoise(u * 5, v * 5, seed) * 0.7f + vnoise(u * 11, v * 11, seed + 3) * 0.3f) * (1 - r * r) : 0;   // rocks
            s[size_t(y * N + x)] = h;
        }
    return s;
}

// Splat rect of a paint dab (inclusive; the paint loop's bounds).
inline Rect splatRect(int sw, int sh, int k, float x, float z, float radius) {
    const float rs = std::max(radius, 0.25f) * float(k), cx = x * float(k), cz = z * float(k);
    Rect r;
    r.j0 = std::max(0, int(cz - rs)); r.j1 = std::min(sh - 1, int(cz + rs) + 1);
    r.i0 = std::max(0, int(cx - rs)); r.i1 = std::min(sw - 1, int(cx + rs) + 1);
    return r;
}
// Material paint: moves the weights of every sample under the brush towards layer (0..3), soft falloff.
inline Rect paintSplat(SplatGrid g, float x, float z, float radius, int layer, float strength, float hardness) {
    if (!g.valid()) return {};
    const int k = g.k, SW = g.sw, SH = g.sh;
    layer = std::clamp(layer, 0, 3);
    const float rs = std::max(radius, 0.25f) * float(k), cx = x * float(k), cz = z * float(k);
    const Rect r = splatRect(SW, SH, k, x, z, radius);
    for (int j = r.j0; j <= r.j1; ++j)
        for (int i = r.i0; i <= r.i1; ++i) {
            const float dd = std::hypot(float(i) - cx, float(j) - cz);
            if (dd > rs) continue;
            float t = std::clamp((1.0f - dd / rs) / std::max(1.0f - hardness, 0.01f), 0.0f, 1.0f);
            t = t * t * (3 - 2 * t) * std::clamp(strength, 0.0f, 1.0f);
            uint8_t* p = &g.rgba[(size_t(j) * size_t(SW) + size_t(i)) * 4];
            for (int l = 0; l < 4; ++l) {
                const float v = float(p[l]) / 255.0f, target = l == layer ? 1.0f : 0.0f;
                p[l] = uint8_t(std::clamp((v + (target - v) * t) * 255.0f + 0.5f, 0.0f, 255.0f));
            }
        }
    return r;
}

// Rect union helper for strokes.
inline void grow(Rect& acc, const Rect& r) {
    if (r.empty()) return;
    if (acc.empty()) { acc = r; return; }
    acc.i0 = std::min(acc.i0, r.i0); acc.j0 = std::min(acc.j0, r.j0);
    acc.i1 = std::max(acc.i1, r.i1); acc.j1 = std::max(acc.j1, r.j1);
}

} // namespace aiverse::world::terrain_brush
