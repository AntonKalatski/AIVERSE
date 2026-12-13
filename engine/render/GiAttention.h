// Attention weight for the GI probe scheduler. Presentation only: no ECS, no GPU.
// Sources, strongest first with a top-down cursor: the cursor, then units (selected or moving) and the
// camera focus as a broad base. Each source is a Gaussian falloff; probe weight is the sum of all terms
// plus a floor, so distant probes are never starved. Use with GiUpdateScheduler::claim(budget, focus, weight).
#pragma once
#include "Math3D.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace aiverse::render {

struct GiAttentionSource {
    float3 position{};
    float radius = 1.0f;     // falloff radius in metres; term is importance * exp(-d^2 / r^2)
    float importance = 1.0f; // multiplier, >= 0
};

struct GiAttentionParams {
    float3 cameraFocus{};
    float cameraRadius = 20.0f;
    float cameraImportance = 1.0f;
    bool hasCursor = false;
    GiAttentionSource cursor{{}, 6.0f, 4.0f};   // used only when hasCursor; the strongest term
    float floor = 0.05f;                        // base weight everywhere
};

inline std::function<float(float3)> makeGiAttentionWeight(const GiAttentionParams& params,
                                                         std::vector<GiAttentionSource> units) {
    return [params, units = std::move(units)](float3 p) {
        const auto falloff = [&](float3 a, float radius) {
            const double dx = double(p.x) - a.x, dy = double(p.y) - a.y, dz = double(p.z) - a.z;
            const double r = std::max(double(radius), 1e-3);
            return std::exp(-(dx * dx + dy * dy + dz * dz) / (r * r));
        };
        double w = double(params.floor)
                 + double(params.cameraImportance) * falloff(params.cameraFocus, params.cameraRadius);
        if (params.hasCursor && params.cursor.importance > 0)
            w += double(params.cursor.importance) * falloff(params.cursor.position, params.cursor.radius);
        for (const auto& u : units)
            if (u.importance > 0) w += double(u.importance) * falloff(u.position, u.radius);
        return float(w);
    };
}

} // namespace aiverse::render
