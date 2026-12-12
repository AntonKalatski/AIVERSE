// Terrain scatter: where a "Vegetation & objects" brush dab puts things (trees, bushes, rocks, any object type).
// Deterministic for a seed: candidates come from an integer hash of (seed, index), are spread uniformly over the
// brush disc and kept only if they respect the minimum spacing (to each other and to objects already there), the
// slope limit and the height band of the ground under them. Each kept candidate gets a yaw and a scale from the same
// hash. The caller turns placements into map objects (editor op terrain_scatter) or anything else.
//
// GPU-TWIN: exempt — interactive authoring control path, at most kMaxCandidates hashed candidates per dab with an
// order-dependent spacing test (each acceptance depends on the previous ones); no bulk compute to move.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace aiverse::world::terrain_scatter {

inline constexpr int kMaxPerDab = 256;        // placements one dab can return
inline constexpr int kMaxCandidates = 1024;   // hashed candidates tested per dab

struct Settings {
    float x = 0, z = 0, radius = 4;      // brush disc, world units
    float densityPer100 = 10;            // target objects per 100 square world units (before spacing / rules)
    float minSpacing = 1;                // world units between any two objects (new and existing)
    uint32_t seed = 1;
    float maxSlopeDeg = 90;              // 0..90; steeper ground is skipped
    float minHeight = -1e9f, maxHeight = 1e9f;   // ground height band, world units
    float scaleMin = 1, scaleMax = 1;    // uniform scale range
    bool randomYaw = true;               // false: yaw 0
};
struct Placement {
    float x = 0, z = 0, y = 0;           // y = ground height at (x, z)
    float yawDeg = 0, scale = 1;
};

namespace detail {
inline uint32_t mix(uint32_t h) {
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return h;
}
inline float unit(uint32_t h) { return float(h >> 8) * (1.0f / 16777216.0f); }   // [0, 1)
} // namespace detail

// height(x, z) -> ground height in world units. existing: (x, z) of objects already on the map near the dab.
template <class HeightFn>
std::vector<Placement> scatter(const Settings& s, HeightFn&& height, const std::vector<std::pair<float, float>>& existing = {}) {
    std::vector<Placement> out;
    const float radius = std::clamp(s.radius, 0.0f, 1e5f);
    if (!(radius > 0) || !(s.densityPer100 > 0)) return out;
    const float area = 3.14159265f * radius * radius;
    const int wanted = int(std::min<double>(kMaxPerDab, std::floor(double(s.densityPer100) * double(area) / 100.0 + 0.5)));
    if (wanted <= 0) return out;
    const int attempts = std::min(kMaxCandidates, wanted * 4);
    const float spacing2 = std::max(0.0f, s.minSpacing) * std::max(0.0f, s.minSpacing);
    const float maxSlope = std::tan(std::clamp(s.maxSlopeDeg, 0.0f, 90.0f) * 3.14159265f / 180.0f);
    const bool slopeLimited = s.maxSlopeDeg < 89.99f;
    const float scaleLo = std::min(s.scaleMin, s.scaleMax), scaleHi = std::max(s.scaleMin, s.scaleMax);
    auto clear = [&](float x, float z) {
        if (spacing2 <= 0) return true;
        for (const auto& [ex, ez] : existing)
            if ((ex - x) * (ex - x) + (ez - z) * (ez - z) < spacing2) return false;
        for (const auto& p : out)
            if ((p.x - x) * (p.x - x) + (p.z - z) * (p.z - z) < spacing2) return false;
        return true;
    };
    for (int n = 0; n < attempts && int(out.size()) < wanted; ++n) {
        const uint32_t h0 = detail::mix(s.seed * 0x9e3779b9u + uint32_t(n) * 0x85ebca6bu + 0x27d4eb2fu);
        const uint32_t h1 = detail::mix(h0 ^ 0x165667b1u), h2 = detail::mix(h1 ^ 0xd3a2646cu), h3 = detail::mix(h2 ^ 0xfd7046c5u);
        const float r = radius * std::sqrt(detail::unit(h0)), a = 6.28318531f * detail::unit(h1);
        const float x = s.x + r * std::cos(a), z = s.z + r * std::sin(a);
        if (!clear(x, z)) continue;
        const float y = float(height(x, z));
        if (!(y >= s.minHeight && y <= s.maxHeight)) continue;
        if (slopeLimited) {
            const float e = 0.5f;
            const float gx = (float(height(x + e, z)) - float(height(x - e, z))) / (2 * e);
            const float gz = (float(height(x, z + e)) - float(height(x, z - e))) / (2 * e);
            if (!(std::sqrt(gx * gx + gz * gz) <= maxSlope + 1e-6f)) continue;   // NaN (off the map) rejected too
        }
        Placement p;
        p.x = x; p.z = z; p.y = y;
        p.yawDeg = s.randomYaw ? std::floor(detail::unit(h2) * 360.0f * 10.0f) / 10.0f : 0.0f;
        p.scale = scaleLo + (scaleHi - scaleLo) * detail::unit(h3);
        p.scale = std::floor(p.scale * 1000.0f + 0.5f) / 1000.0f;
        p.scale = std::clamp(p.scale, scaleLo, scaleHi);
        out.push_back(p);
    }
    return out;
}

} // namespace aiverse::world::terrain_scatter
