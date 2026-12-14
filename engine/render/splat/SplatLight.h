// Light probe from a splat scan (stage G6, docs/splats.md): the irradiance a point inside a scanned place receives
// from the scan itself, as L1 spherical harmonics in the layout of bake::LightProbeGrid (12 floats: a.rgb, bx.rgb,
// by.rgb, bz.rgb; irradiance(n) = a + bx n.x + by n.y + bz n.z). Each splat with opacity a, mean scale r at
// distance s along unit d contributes its colour c (sRGB approximated by gamma 2) over the solid angle
// w = min(a pi r^2 / s^2, 2 pi): M0 += c w, M1 += c w d. When the weights add up to more than the full sphere
// (dense scans overlap) both moments are scaled down to 4 pi. Then a = M0 / 4, b = M1 / 2 (least-squares L1 fit of
// the radiance, convolved with the cosine lobe). Occlusion between splats is ignored: an approximation for ambient
// light of models placed in the scan, not a renderer of the scan.
//
// CPU reference here; GPU twin GpuSplatLight.h, check Tolerance (baked data): the splats are split into
// kSplatLightLanes strided lanes summed in the same order on both sides; stated bound: every coefficient within
// 1e-4 relative of the largest one (checked by tests/render/splat_gpu_fixture.h).
#pragma once
#include "SplatProxy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace aiverse::render::splat {

inline constexpr uint32_t kSplatLightLanes = 4096;
inline constexpr float kSplatLightPi = 3.14159265358979f;

struct alignas(16) SplatLightUniforms {
    float probe[4];      // x, y, z, 0 (object space)
    uint32_t info[4];    // splats, lanes, 0, 0
};

// Linear colour per splat (rgb, 0), from SH DC like splatBaseColour, squared (gamma 2).
inline std::vector<float> packSplatLightColours(const SplatCloud& c) {
    std::vector<float> out(size_t(c.count) * 4, 0.0f);
    for (uint32_t i = 0; i < c.count; ++i) {
        const auto rgb = splatBaseColour(c, i);
        for (int k = 0; k < 3; ++k) out[size_t(i) * 4 + size_t(k)] = rgb[size_t(k)] * rgb[size_t(k)];
    }
    return out;
}

// One lane: sum of (c w, c w d.x, c w d.y, c w d.z) as 4 vec4 (rgb + weight in .w of the first). Same float steps
// as the kernel body in GpuSplatLight.h.
inline void splatLightLane(std::span<const SplatProxySource> src, std::span<const float> col, const SplatLightUniforms& u,
                           uint32_t lane, float out[16]) {
    for (int k = 0; k < 16; ++k) out[k] = 0.0f;
    for (uint32_t i = lane; i < u.info[0]; i += u.info[1]) {
        const SplatProxySource& s = src[i];
        const float dx = s.a[0] - u.probe[0], dy = s.a[1] - u.probe[1], dz = s.a[2] - u.probe[2];
        const float s2 = dx * dx + dy * dy + dz * dz;
        if (!(s2 > 1e-8f)) continue;
        const float r = (s.c[0] + s.c[1] + s.c[2]) * (1.0f / 3.0f);
        const float w = std::min(s.a[3] * kSplatLightPi * r * r / s2, 2.0f * kSplatLightPi);
        const float inv = 1.0f / std::sqrt(s2);
        const float d[3] = {dx * inv, dy * inv, dz * inv};
        for (int k = 0; k < 3; ++k) {
            const float cw = col[size_t(i) * 4 + size_t(k)] * w;
            out[k] += cw;
            out[4 + k] += cw * d[0];
            out[8 + k] += cw * d[1];
            out[12 + k] += cw * d[2];
        }
        out[3] += w;
    }
}

// Lanes -> the 12 probe coefficients (shared by both paths).
inline std::array<float, 12> finishSplatLight(std::span<const float> lanes, uint32_t laneCount, float* totalWeight = nullptr) {
    double m[16] = {};
    for (uint32_t l = 0; l < laneCount; ++l)
        for (int k = 0; k < 16; ++k) m[k] += double(lanes[size_t(l) * 16 + size_t(k)]);
    const double full = 4.0 * 3.14159265358979323846;
    const double scale = m[3] > full ? full / m[3] : 1.0;
    if (totalWeight) *totalWeight = float(m[3]);
    std::array<float, 12> c{};
    for (int k = 0; k < 3; ++k) {
        c[size_t(k)] = float(m[k] * scale / 4.0);
        c[3 + size_t(k)] = float(m[4 + k] * scale / 2.0);
        c[6 + size_t(k)] = float(m[8 + k] * scale / 2.0);
        c[9 + size_t(k)] = float(m[12 + k] * scale / 2.0);
    }
    return c;
}

inline std::array<float, 12> splatLightProbeCpu(const SplatCloud& c, const float probe[3], float* totalWeight = nullptr) {
    const auto src = packSplatProxySources(c);
    const auto col = packSplatLightColours(c);
    SplatLightUniforms u{};
    for (int k = 0; k < 3; ++k) u.probe[k] = probe[k];
    u.info[0] = c.count; u.info[1] = kSplatLightLanes;
    std::vector<float> lanes(size_t(kSplatLightLanes) * 16);
    for (uint32_t l = 0; l < kSplatLightLanes; ++l) splatLightLane(src, col, u, l, &lanes[size_t(l) * 16]);
    return finishSplatLight(lanes, kSplatLightLanes, totalWeight);
}

// Irradiance of the probe for normal n (as bake::LightProbeGrid::irradiance).
inline std::array<float, 3> splatLightIrradiance(const std::array<float, 12>& c, const float n[3]) {
    std::array<float, 3> e{};
    for (int k = 0; k < 3; ++k)
        e[size_t(k)] = std::max(0.0f, c[size_t(k)] + c[3 + size_t(k)] * n[0] + c[6 + size_t(k)] * n[1] + c[9 + size_t(k)] * n[2]);
    return e;
}

} // namespace aiverse::render::splat
