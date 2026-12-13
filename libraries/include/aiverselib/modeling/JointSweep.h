// Modeling library: per-point work of the joint sweep (Joints.h jointSweep), the CPU reference of GpuJointSweep.h.
//
// Inputs: points (moving points first, then the other parts' points; bind-pose world space), triangles (moving first,
// then the others), and per sample a 3x4 forward transform (moving part, bind -> posed) with its inverse. One work item
// per (sample, point): a moving point is posed with the forward transform and tested against the other triangles; an
// other point is brought into the moving part's bind frame with the inverse and tested against the moving triangles.
// Result per item: the distance to the nearest triangle and whether a fixed ray from the point crosses an odd number of
// triangles (inside a closed surface). Header-only, so the GPU fixture needs no library link.
#pragma once
#include "engine/render/Math3D.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::modeling {

struct JointSweepInput {
    std::vector<std::array<float, 4>> points;      // xyz, 0
    std::vector<std::array<float, 4>> triangles;   // 3 per triangle: a, b, c (xyz, 0)
    std::vector<std::array<float, 4>> transforms;  // 6 per sample: forward rows 0..2, inverse rows 0..2 (3x4, row-major)
    uint32_t movingPoints = 0, otherPoints = 0, movingTriangles = 0, otherTriangles = 0, samples = 0;
    uint32_t items() const { return samples * (movingPoints + otherPoints); }
};

// Fixed ray direction for the inside test (irrational-looking, off every axis and diagonal).
inline constexpr float kJointSweepRay[3] = {0.52867f, 0.61421f, 0.58585f};

namespace joint_sweep_detail {
using render::float3;
inline float3 v3(const std::array<float, 4>& a) { return {a[0], a[1], a[2]}; }
inline float d3(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float3 c3(float3 a, float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float3 s3(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float3 m3(float3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float3 a3(float3 a, float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
// Squared distance from p to triangle abc (closest point by Voronoi regions, Ericson 5.1.5).
inline float pointTriangle2(float3 p, float3 a, float3 b, float3 c) {
    const float3 ab = s3(b, a), ac = s3(c, a), ap = s3(p, a);
    const float d1 = d3(ab, ap), d2 = d3(ac, ap);
    float3 q;
    if (d1 <= 0.f && d2 <= 0.f) q = a;
    else {
        const float3 bp = s3(p, b);
        const float d3v = d3(ab, bp), d4 = d3(ac, bp);
        if (d3v >= 0.f && d4 <= d3v) q = b;
        else {
            const float vc = d1 * d4 - d3v * d2;
            if (vc <= 0.f && d1 >= 0.f && d3v <= 0.f) q = a3(a, m3(ab, d1 / (d1 - d3v)));
            else {
                const float3 cp = s3(p, c);
                const float d5 = d3(ab, cp), d6 = d3(ac, cp);
                if (d6 >= 0.f && d5 <= d6) q = c;
                else {
                    const float vb = d5 * d2 - d1 * d6;
                    if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f) q = a3(a, m3(ac, d2 / (d2 - d6)));
                    else {
                        const float va = d3v * d6 - d5 * d4;
                        if (va <= 0.f && (d4 - d3v) >= 0.f && (d5 - d6) >= 0.f)
                            q = a3(b, m3(s3(c, b), (d4 - d3v) / ((d4 - d3v) + (d5 - d6))));
                        else {
                            const float den = 1.f / (va + vb + vc);
                            q = a3(a3(a, m3(ab, vb * den)), m3(ac, vc * den));
                        }
                    }
                }
            }
        }
    }
    const float3 e = s3(p, q);
    return d3(e, e);
}
// Does the ray p + t·dir (t > 0) cross triangle abc (Moller-Trumbore)?
inline bool rayCrosses(float3 p, float3 a, float3 b, float3 c) {
    const float3 dir{kJointSweepRay[0], kJointSweepRay[1], kJointSweepRay[2]};
    const float3 e1 = s3(b, a), e2 = s3(c, a), pv = c3(dir, e2);
    const float det = d3(e1, pv);
    if (std::fabs(det) < 1e-12f) return false;
    const float inv = 1.f / det;
    const float3 tv = s3(p, a);
    const float u = d3(tv, pv) * inv;
    if (u < 0.f || u > 1.f) return false;
    const float3 qv = c3(tv, e1);
    const float v = d3(dir, qv) * inv;
    if (v < 0.f || u + v > 1.f) return false;
    return d3(e2, qv) * inv > 0.f;
}
inline float3 xform(const std::array<float, 4>* rows, float3 p) {
    return {rows[0][0] * p.x + rows[0][1] * p.y + rows[0][2] * p.z + rows[0][3],
            rows[1][0] * p.x + rows[1][1] * p.y + rows[1][2] * p.z + rows[1][3],
            rows[2][0] * p.x + rows[2][1] * p.y + rows[2][2] * p.z + rows[2][3]};
}
} // namespace joint_sweep_detail

// One work item: item = sample * (movingPoints + otherPoints) + point.
inline void jointSweepItem(const JointSweepInput& in, uint32_t item, float& distance, uint32_t& inside) {
    using namespace joint_sweep_detail;
    const uint32_t n = in.movingPoints + in.otherPoints;
    const uint32_t k = item / n, i = item - k * n;
    const bool moving = i < in.movingPoints;
    const float3 p = xform(&in.transforms[size_t(k) * 6 + (moving ? 0 : 3)], v3(in.points[i]));
    const uint32_t first = moving ? in.movingTriangles : 0u, count = moving ? in.otherTriangles : in.movingTriangles;
    float best = 3.0e38f;
    uint32_t crossings = 0;
    for (uint32_t t = first; t < first + count; ++t) {
        const float3 a = v3(in.triangles[size_t(t) * 3]), b = v3(in.triangles[size_t(t) * 3 + 1]), c = v3(in.triangles[size_t(t) * 3 + 2]);
        const float d2 = pointTriangle2(p, a, b, c);
        if (d2 < best) best = d2;
        if (rayCrosses(p, a, b, c)) ++crossings;
    }
    distance = std::sqrt(best);
    inside = crossings & 1u;
}
inline void jointSweepAll(const JointSweepInput& in, std::vector<float>& distance, std::vector<uint32_t>& inside) {
    const uint32_t total = in.items();
    distance.assign(total, 0.f);
    inside.assign(total, 0u);
    for (uint32_t i = 0; i < total; ++i) jointSweepItem(in, i, distance[i], inside[i]);
}

} // namespace aiverse::modeling
