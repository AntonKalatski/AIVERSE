// Frozen copy of the editor's detail sculpt / splat paint before the move to engine/world/TerrainBrush.h
// (apps/editor/core/TerrainDetailOps.cpp at 377b9384). Do not edit: terrain_brush_test compares the engine kernel
// with it bit for bit.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace terrain_brush_legacy {
enum class Sculpt { Raise, Lower, Smooth, Flatten, Noise, Set, Erode, Stamp };
struct LegacyMap { int w = 0, h = 0, detailScale = 0; std::vector<int16_t> detail; std::vector<uint8_t> detailSplat; };
inline int16_t q16(float h) { return int16_t(std::clamp(std::lround(h * 16.0f), -32768l, 32767l)); }
inline float f16(int16_t v) { return float(v) / 16.0f; }
uint32_t hashI(int x, int y, uint32_t s) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float vnoise(float x, float y, uint32_t s) {
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    float fx = x - float(xi), fy = y - float(yi);
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    auto v = [&](int a, int b) { return float(hashI(a, b, s) & 0xffff) * (2.0f / 65535.0f) - 1.0f; };
    const float a = v(xi, yi) + (v(xi + 1, yi) - v(xi, yi)) * fx, b = v(xi, yi + 1) + (v(xi + 1, yi + 1) - v(xi, yi + 1)) * fx;
    return a + (b - a) * fy;
}

struct DabResult { int i0 = 0, j0 = 0, i1 = -1, j1 = -1; };

// One dab at sample resolution. x, z in world units (cells), radius in world units.
inline DabResult detailDab(LegacyMap& d, Sculpt op, float x, float z, float radius, float strength, float hardness, uint32_t seed,
                           const std::vector<float>* stamp, int stampW, int stampH, float angle) {
    const int k = d.detailScale, SW = d.w * k + 1, SH = d.h * k + 1;
    const float rs = std::max(radius, 0.25f) * float(k);      // radius in samples
    const float cx = x * float(k), cz = z * float(k);
    DabResult r;
    r.i0 = std::max(0, int(std::floor(cx - rs))); r.i1 = std::min(SW - 1, int(std::ceil(cx + rs)));
    r.j0 = std::max(0, int(std::floor(cz - rs))); r.j1 = std::min(SH - 1, int(std::ceil(cz + rs)));
    if (r.i0 > r.i1 || r.j0 > r.j1) return r;
    auto at = [&](int i, int j) -> int16_t& { return d.detail[size_t(std::clamp(j, 0, SH - 1)) * size_t(SW) + size_t(std::clamp(i, 0, SW - 1))]; };
    // falloff: 1 inside hardness * radius, smooth to 0 at the rim
    auto fall = [&](float dd) {
        const float t = std::clamp((1.0f - dd / rs) / std::max(1.0f - hardness, 0.01f), 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    };
    float target = 0, wsum = 0;
    if (op == Sculpt::Flatten) {
        for (int j = r.j0; j <= r.j1; ++j)
            for (int i = r.i0; i <= r.i1; ++i) {
                const float dd = std::hypot(float(i) - cx, float(j) - cz);
                if (dd > rs) continue;
                const float w = fall(dd);
                target += f16(at(i, j)) * w; wsum += w;
            }
        target = wsum > 0 ? target / wsum : 0;
    }
    // snapshot (with a margin) for smooth / erode
    const int m = op == Sculpt::Erode ? 2 : 1, RW = r.i1 - r.i0 + 1 + 2 * m, RH = r.j1 - r.j0 + 1 + 2 * m;
    std::vector<float> snap;
    if (op == Sculpt::Smooth || op == Sculpt::Erode) {
        snap.resize(size_t(RW) * size_t(RH));
        for (int j = 0; j < RH; ++j) for (int i = 0; i < RW; ++i) snap[size_t(j) * size_t(RW) + size_t(i)] = f16(at(r.i0 - m + i, r.j0 - m + j));
    }
    auto sn = [&](int i, int j) { return snap[size_t(j - r.j0 + m) * size_t(RW) + size_t(i - r.i0 + m)]; };
    const float ca = std::cos(angle), sa = std::sin(angle);
    const float inv = 1.0f / float(k);
    for (int j = r.j0; j <= r.j1; ++j)
        for (int i = r.i0; i <= r.i1; ++i) {
            const float dd = std::hypot(float(i) - cx, float(j) - cz);
            if (dd > rs) continue;
            const float f = fall(dd);
            float h = f16(at(i, j));
            const float wx = float(i) * inv, wz = float(j) * inv;
            switch (op) {
                case Sculpt::Raise: h += strength * f; break;
                case Sculpt::Lower: h -= strength * f; break;
                case Sculpt::Set: h += (strength - h) * f; break;
                case Sculpt::Flatten: h += (target - h) * f * std::clamp(strength, 0.0f, 1.0f); break;
                case Sculpt::Noise: {
                    // ridged + smooth noise at two scales relative to the brush (small forms)
                    const float s1 = 3.0f / std::max(radius, 0.5f);
                    const float n = vnoise(wx * s1, wz * s1, seed) * 0.6f + vnoise(wx * s1 * 3.1f, wz * s1 * 3.1f, seed + 5) * 0.3f +
                                    (1.0f - std::fabs(vnoise(wx * s1 * 7.3f, wz * s1 * 7.3f, seed + 9))) * 0.1f;
                    h += strength * f * n;
                    break;
                }
                case Sculpt::Smooth: {
                    float s = 0;
                    for (int b = -1; b <= 1; ++b) for (int a = -1; a <= 1; ++a) s += sn(std::clamp(i + a, r.i0 - 1, r.i1 + 1), std::clamp(j + b, r.j0 - 1, r.j1 + 1));
                    h += (s / 9.0f - h) * f * std::clamp(strength, 0.0f, 1.0f);
                    break;
                }
                case Sculpt::Erode: {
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
                    out *= 1.0f + 0.5f * vnoise(wx * 4.0f, wz * 4.0f, seed + 17);
                    h += out * f * std::clamp(strength, 0.0f, 1.0f);
                    break;
                }
                case Sculpt::Stamp: {
                    if (!stamp || stampW < 2 || stampH < 2) break;
                    // brush image (0..1) rotated and scaled to the brush diameter, added as height
                    const float u = (float(i) - cx) / rs, v = (float(j) - cz) / rs;
                    const float su = (ca * u - sa * v) * 0.5f + 0.5f, sv = (sa * u + ca * v) * 0.5f + 0.5f;
                    if (su < 0 || sv < 0 || su > 1 || sv > 1) break;
                    const float px = su * float(stampW - 1), py = sv * float(stampH - 1);
                    const int a0 = int(px), b0 = int(py), a1 = std::min(a0 + 1, stampW - 1), b1 = std::min(b0 + 1, stampH - 1);
                    const float fx = px - float(a0), fy = py - float(b0);
                    auto S = [&](int a, int b) { return (*stamp)[size_t(b) * size_t(stampW) + size_t(a)]; };
                    const float sv2 = (S(a0, b0) * (1 - fx) + S(a1, b0) * fx) * (1 - fy) + (S(a0, b1) * (1 - fx) + S(a1, b1) * fx) * fy;
                    h += strength * sv2 * std::min(1.0f, f * 4.0f);
                    break;
                }
            }
            at(i, j) = q16(h);
        }
    return r;
}


inline void paintSplat(LegacyMap& d, float x, float z, float radius, int layer, float strength, float hardness) {
    const int k = d.detailScale, SW = d.w * k + 1, SH = d.h * k + 1;
    const float rs = std::max(radius, 0.25f) * float(k), cx = x * float(k), cz = z * float(k);
    for (int j = std::max(0, int(cz - rs)); j <= std::min(SH - 1, int(cz + rs) + 1); ++j)
        for (int i = std::max(0, int(cx - rs)); i <= std::min(SW - 1, int(cx + rs) + 1); ++i) {
            const float dd = std::hypot(float(i) - cx, float(j) - cz);
            if (dd > rs) continue;
            float t = std::clamp((1.0f - dd / rs) / std::max(1.0f - hardness, 0.01f), 0.0f, 1.0f);
            t = t * t * (3 - 2 * t) * std::clamp(strength, 0.0f, 1.0f);
            uint8_t* p = &d.detailSplat[(size_t(j) * size_t(SW) + size_t(i)) * 4];
            for (int l = 0; l < 4; ++l) {
                const float v = float(p[l]) / 255.0f, target = l == layer ? 1.0f : 0.0f;
                p[l] = uint8_t(std::clamp((v + (target - v) * t) * 255.0f + 0.5f, 0.0f, 255.0f));
            }
        }
}


} // namespace terrain_brush_legacy
