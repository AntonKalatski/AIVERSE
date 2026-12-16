#pragma once
#include "QualityGovernor.h"
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>

namespace aiverse::render::strata {

// GPU-TWIN: exempt — scalar host policy for one view, no new geometry computation.
// Keep the same governor's slow-window, cooldown and recovery decisions.
// At reduced resolution, use one triangle per rendered pixel scaled by
// the retained pixel fraction. Releasing the last rung restores authored detail.
inline uint64_t adaptiveTriangleTarget(const QualityGovernor& governor, int width, int height) {
    if (governor.locked() || governor.resolutionLevel() == 0 ||
        governor.absoluteSlowMs() <= 0 || width <= 0 || height <= 0) return 0;
    const double scale = governor.resolutionScale();
    const double triangles = double(width) * double(height) * scale * scale;
    return triangles < 1 ? 1 : uint64_t(triangles + 0.5);
}

struct TriangleBudget {
    uint64_t target = 0;
    uint64_t lastTotal = 0;
    float scale = 1.f;
    bool pinned = false;

    void configure(bool authored, double triangles, const char* overrideValue) {
        *this = {};
        const bool supplied = overrideValue && *overrideValue;
        pinned = authored || supplied; // an explicit zero disables budgeting
        const double value = supplied ? std::atof(overrideValue) : triangles;
        if (std::isfinite(value) && value > 0) {
            constexpr auto limit = std::numeric_limits<uint64_t>::max();
            target = value >= double(limit) ? limit : uint64_t(value);
        }
    }

    void setAdaptive(uint64_t requested, uint64_t total) {
        if (pinned || target == requested) return;
        target = requested;
        lastTotal = total; // first interval starts here, never charge the whole scene lifetime
        if (!target) scale = 1.f;
    }
};

} // namespace aiverse::render::strata
