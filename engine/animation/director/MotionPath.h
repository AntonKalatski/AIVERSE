#pragma once
// Motion Director: a root trajectory for guided animation. Presentation/authoring data, float only (the result is an
// animation clip, never simulation state). Curve formulas are the shared kernels in engine/core/CurveKernels.h, the
// same bodies the deterministic FixedCurves.h uses.
//
// GPU-TWIN: exempt — editor authoring: one path per edit, at most kMaxPoints * kSamplesPerSegment arc samples;
// rebuilt only when the author moves a point. Bulk per-frame evaluation of a sequence gets its twin in stage G6.
#include "../../core/CurveKernels.h"
#include "../../render/Math3D.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::animation::director {

using render::float3;

enum class PathInterpolation : uint8_t { Linear, CatmullRom };

class MotionPath {
public:
    static constexpr size_t kMaxPoints = 1024;
    static constexpr int kSamplesPerSegment = 16;

    std::vector<float3> points;
    PathInterpolation interpolation = PathInterpolation::CatmullRom;
    bool closed = false;

    // Validates the points and builds the arc-length table. Returns false with a reason on bad input; on failure the
    // path keeps its previous table cleared, so sampling returns the first point.
    bool build(std::string* error = nullptr) {
        arc_.clear();
        auto fail = [&](const char* m) { if (error) *error = m; return false; };
        if (points.size() < 2) return fail("path needs at least two points");
        if (points.size() > kMaxPoints) return fail("path has too many points");
        for (auto p : points)
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return fail("path point is not finite");
        const size_t n = segments() * size_t(kSamplesPerSegment);
        arc_.reserve(n + 1);
        arc_.push_back(0.f);
        float3 prev = positionAtParameter(0.f);
        for (size_t i = 1; i <= n; ++i) {
            const float3 p = positionAtParameter(float(i) / float(kSamplesPerSegment));
            arc_.push_back(arc_.back() + render::length(p - prev));
            prev = p;
        }
        if (!(arc_.back() > 1e-6f)) { arc_.clear(); return fail("path has zero length"); }
        return true;
    }
    bool built() const { return !arc_.empty(); }
    size_t segments() const { return points.size() < 2 ? 0 : (closed ? points.size() : points.size() - 1); }
    float length() const { return arc_.empty() ? 0.f : arc_.back(); }

    // Position at global parameter u in [0, segments()] (segment index + local t).
    float3 positionAtParameter(float u) const {
        if (points.empty()) return {};
        size_t i; float t; locate(u, i, t);
        if (interpolation == PathInterpolation::Linear) return render::lerp(point(i), point(i + 1), t);
        return curveCatmullRom(control(i, -1), point(i), point(i + 1), control(i, 2), t, 0.5f);
    }
    float3 tangentAtParameter(float u) const {
        if (points.size() < 2) return {0, 0, 1};
        size_t i; float t; locate(u, i, t);
        float3 d = interpolation == PathInterpolation::Linear
                       ? point(i + 1) - point(i)
                       : curveCatmullRomDerivative(control(i, -1), point(i), point(i + 1), control(i, 2), t, 0.5f);
        if (render::length(d) < 1e-6f) d = point(i + 1) - point(i);
        return render::normalize(d);
    }
    // Arc-length parameterisation: distance is clamped to [0, length()].
    float parameterAtDistance(float distance) const {
        if (arc_.size() < 2) return 0.f;
        return curveArcParameter(arc_, distance) * float(segments());
    }
    float3 positionAtDistance(float distance) const { return positionAtParameter(parameterAtDistance(distance)); }
    float3 tangentAtDistance(float distance) const { return tangentAtParameter(parameterAtDistance(distance)); }
    const std::vector<float>& arcTable() const { return arc_; }

private:
    std::vector<float> arc_;

    void locate(float u, size_t& i, float& t) const {
        const size_t segs = segments();
        if (!segs) { i = 0; t = 0; return; }
        u = std::clamp(u, 0.f, float(segs));
        i = std::min(size_t(u), segs - 1);
        t = u - float(i);
    }
    float3 point(size_t i) const {
        const size_t n = points.size();
        return closed ? points[i % n] : points[std::min(i, n - 1)];
    }
    // Catmull-Rom neighbour: wraps on closed paths; open ends are reflected so the end tangent follows the end segment.
    float3 control(size_t i, int offset) const {
        const size_t n = points.size();
        if (closed) return points[(i + n + size_t(offset + int(n))) % n];
        if (offset < 0) return i == 0 ? points[0] * 2.f - points[std::min<size_t>(1, n - 1)] : points[i - 1];
        const size_t j = i + size_t(offset);
        if (j < n) return points[j];
        return points[n - 1] * 2.f - points[n >= 2 ? n - 2 : 0];
    }
};

} // namespace aiverse::animation::director
