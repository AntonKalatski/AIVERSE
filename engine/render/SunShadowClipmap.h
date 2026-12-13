// CPU policy for the directional sun-shadow clipmap. No GPU allocations or
// alternative page allocator: physical slots and generations belong to gfx.
#pragma once

#include "engine/gfx/VirtualTextureFeedback.h"
#include "VirtualShadowPageCache.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <tuple>
#include <vector>

namespace aiverse::render {

inline constexpr int kSunVsmPageTexels = kVirtualShadowPageTexels;
inline constexpr int kSunVsmPagesPerLevel = 128;
inline constexpr int kSunVsmLevels = 8;
inline constexpr double kSunVsmBaseTexel = 15.0 / 2048.0;
inline constexpr int64_t kSunVsmCoordinateLimit = int64_t{1} << 29;
inline constexpr size_t kSunVsmMaxRequests = kVirtualShadowMaxRequests;

inline double sunVsmTexel(int level) {
    return level >= 0 && level < kSunVsmLevels
        ? std::ldexp(kSunVsmBaseTexel, level) : 0.0;
}
inline double sunVsmPageSpan(int level) {
    return sunVsmTexel(level) * kSunVsmPageTexels;
}
inline int sunVsmWrap(int64_t v) {
    const auto r = v % kSunVsmPagesPerLevel;
    return int(r < 0 ? r + kSunVsmPagesPerLevel : r);
}

struct SunVsmPage {
    int level = -1;
    int64_t x = 0, y = 0;
    bool valid() const {
        return level >= 0 && level < kSunVsmLevels &&
            x >= -kSunVsmCoordinateLimit && x <= kSunVsmCoordinateLimit &&
            y >= -kSunVsmCoordinateLimit && y <= kSunVsmCoordinateLimit;
    }
    bool operator==(const SunVsmPage&) const = default;
    bool operator<(const SunVsmPage& b) const {
        return std::tie(level, y, x) < std::tie(b.level, b.y, b.x);
    }
    // Clipmap levels are logical layers, not VT mips: cross-level fallback
    // must use the corresponding world coordinate, not a local parent key.
    gfx::VirtualPageKey key() const {
        return valid() ? gfx::VirtualPageKey{0, sunVsmWrap(x), sunVsmWrap(y), level}
                       : gfx::VirtualPageKey{};
    }
};

inline bool sunVsmPageCoordinate(double metres, int level, int64_t& out) {
    const double span = sunVsmPageSpan(level);
    if (!std::isfinite(metres) || span <= 0.0) return false;
    const double cell = std::floor(metres / span);
    if (!std::isfinite(cell) || cell < -double(kSunVsmCoordinateLimit) ||
        cell > double(kSunVsmCoordinateLimit)) return false;
    out = int64_t(cell);
    return true;
}

struct SunVsmWindow {
    int64_t minX = 0, minY = 0;
    bool contains(SunVsmPage p, int guard = 0) const {
        return p.valid() && guard >= 0 && guard < kSunVsmPagesPerLevel / 2 &&
            p.x >= minX + guard && p.x < minX + kSunVsmPagesPerLevel - guard &&
            p.y >= minY + guard && p.y < minY + kSunVsmPagesPerLevel - guard;
    }
};

// Retain this immutable snapshot with each feedback readback. spaceRevision
// identifies the stable light basis AND depth encoding (not camera position).
struct SunVsmFrame {
    std::array<SunVsmWindow, kSunVsmLevels> windows{};
    uint64_t spaceRevision = 0;

    static SunVsmFrame at(double lightX, double lightY, uint64_t revision) {
        SunVsmFrame f;
        if (!revision) return f;
        for (int l = 0; l < kSunVsmLevels; ++l) {
            int64_t x, y;
            if (!sunVsmPageCoordinate(lightX, l, x) ||
                !sunVsmPageCoordinate(lightY, l, y) ||
                x < -kSunVsmCoordinateLimit + kSunVsmPagesPerLevel ||
                x > kSunVsmCoordinateLimit - kSunVsmPagesPerLevel ||
                y < -kSunVsmCoordinateLimit + kSunVsmPagesPerLevel ||
                y > kSunVsmCoordinateLimit - kSunVsmPagesPerLevel) return {};
            f.windows[size_t(l)] = {x - kSunVsmPagesPerLevel / 2,
                                     y - kSunVsmPagesPerLevel / 2};
        }
        f.spaceRevision = revision;
        return f;
    }
    bool valid() const {
        if (!spaceRevision) return false;
        for (const auto& w : windows)
            if (w.minX < -kSunVsmCoordinateLimit ||
                w.minX > kSunVsmCoordinateLimit - kSunVsmPagesPerLevel + 1 ||
                w.minY < -kSunVsmCoordinateLimit ||
                w.minY > kSunVsmCoordinateLimit - kSunVsmPagesPerLevel + 1)
                return false;
        return true;
    }
    bool contains(SunVsmPage p, int guard = 0) const {
        return spaceRevision && p.valid() &&
            windows[size_t(p.level)].contains(p, guard);
    }
    SunVsmPage pageAt(double lightX, double lightY, int level,
                      int guard = 0) const {
        SunVsmPage p{level, 0, 0};
        if (!sunVsmPageCoordinate(lightX, level, p.x) ||
            !sunVsmPageCoordinate(lightY, level, p.y) || !contains(p, guard))
            return {};
        return p;
    }
    SunVsmPage fromKey(gfx::VirtualPageKey k) const {
        if (!spaceRevision || k.mip != 0 || k.layer < 0 || k.layer >= kSunVsmLevels ||
            k.x < 0 || k.x >= kSunVsmPagesPerLevel ||
            k.y < 0 || k.y >= kSunVsmPagesPerLevel) return {};
        const auto& w = windows[size_t(k.layer)];
        const SunVsmPage p{k.layer, w.minX + sunVsmWrap(int64_t(k.x) - w.minX),
                                    w.minY + sunVsmWrap(int64_t(k.y) - w.minY)};
        return contains(p) ? p : SunVsmPage{};
    }
};

inline double sunVsmQualityLimit(double eyeDistance) {
    if (!std::isfinite(eyeDistance) || eyeDistance < 0.0) return 0.0;
    if (eyeDistance <= 50.0) return 0.02;
    if (eyeDistance <= 400.0) return 0.02 + (eyeDistance - 50.0) * (0.04 / 350.0);
    return 0.06 * (eyeDistance / 400.0);
}

struct SunVsmSelection {
    SunVsmPage page;
    double texelMetres = 0.0;
    bool withinQualityLimit = false;
};

// footprint = metres of light-plane footprint per screen pixel, measured from
// reconstructed receiver neighbours. Prefer the coarsest level no larger
// than the footprint/quality bound, but never invent a level outside coverage.
// Reserve one page at the clip edge for neighbour filtering; a coverage-driven
// coarser choice is explicitly identified by withinQualityLimit.
inline SunVsmSelection sunVsmSelect(const SunVsmFrame& f, double x, double y,
                                     double eyeDistance, double footprint) {
    const double limit = sunVsmQualityLimit(eyeDistance);
    if (!f.valid() || limit <= 0.0 || !std::isfinite(footprint) || footprint < 0.0)
        return {};
    const double wanted = std::min(limit, footprint);
    SunVsmSelection finest{}, best{};
    for (int l = 0; l < kSunVsmLevels; ++l) {
        const auto p = f.pageAt(x, y, l, 1);
        if (!p.valid()) continue;
        const double texel = sunVsmTexel(l);
        const SunVsmSelection candidate{p, texel, texel <= limit};
        if (!finest.page.valid()) finest = candidate;
        if (texel <= wanted) best = candidate;
    }
    return best.page.valid() ? best : finest;
}

inline gfx::VirtualTextureFeedbackConfig sunVsmFeedbackConfig(
        size_t maxRequests = kSunVsmMaxRequests) {
    gfx::VirtualTextureFeedbackConfig cfg;
    cfg.tilesX = cfg.tilesY = kSunVsmPagesPerLevel;
    cfg.mipLevels = 1;
    cfg.virtualLayers = kSunVsmLevels;
    cfg.maxUniquePages = cfg.maxVisibleRegions =
        std::clamp(maxRequests, size_t(1), kSunVsmMaxRequests);
    return cfg;
}

struct SunVsmRequest {
    SunVsmPage page;
    int priority = 0;
};

// Decode existing VT feedback regions using the ORIGINAL window, not the
// current window. Reject stale light bases and pages that have left coverage.
inline SunVsmRequest sunVsmFeedbackRequest(const gfx::VirtualTextureVisibleRegion& r,
        const SunVsmFrame& captured, const SunVsmFrame& current) {
    if (!captured.valid() || !current.valid() ||
        captured.spaceRevision != current.spaceRevision ||
        r.desiredMip != 0 || r.layer < 0 || r.layer >= kSunVsmLevels ||
        !std::isfinite(r.u0) || !std::isfinite(r.v0) ||
        r.u0 < 0 || r.u0 >= 1 || r.v0 < 0 || r.v0 >= 1) return {};
    const int x = int(r.u0 * kSunVsmPagesPerLevel);
    const int y = int(r.v0 * kSunVsmPagesPerLevel);
    const auto p = captured.fromKey({0, x, y, r.layer});
    return current.contains(p) ? SunVsmRequest{p, r.priority} : SunVsmRequest{};
}

struct SunVsmBounds {
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    bool valid() const {
        return std::isfinite(minX) && std::isfinite(minY) &&
            std::isfinite(maxX) && std::isfinite(maxY) &&
            minX <= maxX && minY <= maxY;
    }
    bool touches(SunVsmPage p) const {
        if (!p.valid() || !valid()) return false;
        const double s = sunVsmPageSpan(p.level);
        return maxX >= double(p.x)*s && minX <= double(p.x+1)*s &&
               maxY >= double(p.y)*s && minY <= double(p.y+1)*s;
    }
};

// A bounded list of conservative sun-ray exclusions. Every page at every
// level intersecting an omitted source is unsafe, including filter neighbours.
inline constexpr size_t kSunVsmMaxExcludedBounds=kVirtualShadowMaxExcludedBounds;
inline bool sunVsmPageExcluded(SunVsmPage page,std::span<const SunVsmBounds> bounds) {
    return std::any_of(bounds.begin(),bounds.end(),[&](const auto& b){return b.touches(page);});
}

// Directional specialization of the shared physical page cache.
struct SunVsmPagePolicy {
    using Page=SunVsmPage;
    using Frame=SunVsmFrame;
    using Bounds=SunVsmBounds;
    using Request=SunVsmRequest;
    static constexpr int tilesX=kSunVsmPagesPerLevel,tilesY=kSunVsmPagesPerLevel,layers=kSunVsmLevels;
    static bool preserves(const Frame& old,const Frame& next,Page page){
        return old.spaceRevision==next.spaceRevision&&next.contains(page);
    }
};
using SunVsmJob=VirtualShadowPageJob<SunVsmPage>;
using SunVsmPlanStats=VirtualShadowPlanStats;
using SunVsmPageCache=VirtualShadowPageCache<SunVsmPagePolicy>;

} // namespace aiverse::render
