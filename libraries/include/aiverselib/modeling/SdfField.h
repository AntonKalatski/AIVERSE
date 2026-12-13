// Modeling library: volume field program (docs/modeling.md, "Volume CSG geometry").
// A volume is a flat list of field operations in dependency order; every operation reads only earlier values, so
// one pass evaluates the whole program at a point. The same layout feeds the GPU twin (GpuSdfField.h).
// Values are positive inside the solid. Exact signed-distance primitives store -distance; the legacy box and
// cylinder keep their original slab formulas so existing documents build the same mesh.
#pragma once
#include "engine/render/Model.h"
#include "../algorithms/Noise.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace aiverse::modeling {

enum class SdfKind : uint8_t {
    // Legacy (document version 1 volume fields).
    Sphere, Box, Cylinder, Density, Noise, Union, Subtract, Intersect,
    // Exact primitives.
    RoundedBox, Capsule, Torus, Cone, Ellipsoid, Plane, MeshDistance,
    // Smooth booleans (radius k) and unary operations.
    SmoothUnion, SmoothSubtract, SmoothIntersect, Shell, Offset,
};

inline constexpr size_t kSdfMaxFields = 48;

struct SdfOp {
    SdfKind kind{};
    render::float3 center{}, size{1, 1, 1};
    float radius = .5f, radius2 = .1f, frequency = 1, amplitude = 1, threshold = .5f, k = 0;
    int left = -1, right = -1, dimension = 0, seed = 0;
    // Frame of a primitive: mirror p about the volume origin planes, q = rotation^T (p - center), then repeat, twist, bend.
    bool rotated = false;
    std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};   // row-major R, local -> world
    uint8_t mirror = 0;                                         // bit 0 x, 1 y, 2 z: p = |p| before the frame
    render::float3 repeatSpacing{0, 0, 0};                      // 0 on an axis: no repetition
    std::array<int, 3> repeatCount{1, 1, 1};
    float twist = 0, bend = 0;                                  // radians per metre (around local Y / Z)
    std::vector<uint8_t> texels;                                // Density
    // MeshDistance: baked signed distances (negative inside), x fastest.
    render::float3 gridOrigin{};
    float gridSpacing = 1;
    std::vector<float> grid;
};

struct SdfProgram {
    std::vector<SdfOp> ops;
    // True when every operation is 1-Lipschitz (|value(p)-value(q)| <= |p-q|), plus noiseMargin for bounded noise:
    // a brick whose centre value exceeds its half diagonal (+ margin) has no surface and is skipped.
    bool lipschitz = true;
    float noiseMargin = 0;
};

namespace sdf_detail {
inline float len2(float x, float y) { return std::sqrt(x * x + y * y); }
inline float len3(render::float3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
// Quadratic polynomial smooth minimum of two signed distances (k > 0).
inline float smin(float a, float b, float k) {
    const float h = std::max(k - std::abs(a - b), 0.f) / k;
    return std::min(a, b) - h * h * k * .25f;
}
template<class Samples>
float trilinear(const Samples& samples, int side, float x, float y, float z) {
    x = std::clamp(x, 0.f, float(side - 1)); y = std::clamp(y, 0.f, float(side - 1)); z = std::clamp(z, 0.f, float(side - 1));
    const int i = std::min(int(x), side - 2), j = std::min(int(y), side - 2), k = std::min(int(z), side - 2);
    auto row = [&](int yy, int zz) {
        const size_t at = (size_t(zz) * side + yy) * side + i;
        return std::lerp(float(samples[at]), float(samples[at + 1]), x - i);
    };
    return std::lerp(std::lerp(row(j, k), row(j + 1, k), y - j), std::lerp(row(j, k + 1), row(j + 1, k + 1), y - j), z - k);
}
inline render::float3 localPoint(const SdfOp& f, render::float3 p) {
    // Mirror planes pass through the volume origin, so a mirrored primitive gets a twin on the other side.
    if (f.mirror & 1) p.x = std::abs(p.x);
    if (f.mirror & 2) p.y = std::abs(p.y);
    if (f.mirror & 4) p.z = std::abs(p.z);
    render::float3 q = p - f.center;
    if (f.rotated) {
        const auto& r = f.rotation;   // R^T q
        q = {r[0] * q.x + r[3] * q.y + r[6] * q.z, r[1] * q.x + r[4] * q.y + r[7] * q.z, r[2] * q.x + r[5] * q.y + r[8] * q.z};
    }
    auto repeat = [](float v, float s, int c) {
        if (s <= 0 || c <= 1) return v;
        const float a = v + s * float(c - 1) * .5f;
        return a - s * std::clamp(std::round(a / s), 0.f, float(c - 1));
    };
    q = {repeat(q.x, f.repeatSpacing.x, f.repeatCount[0]), repeat(q.y, f.repeatSpacing.y, f.repeatCount[1]),
         repeat(q.z, f.repeatSpacing.z, f.repeatCount[2])};
    if (f.twist != 0) {
        const float a = f.twist * q.y, c = std::cos(a), s = std::sin(a);
        q = {c * q.x + s * q.z, q.y, -s * q.x + c * q.z};
    }
    if (f.bend != 0) {
        const float a = f.bend * q.x, c = std::cos(a), s = std::sin(a);
        q = {c * q.x + s * q.y, -s * q.x + c * q.y, q.z};
    }
    return q;
}
// Signed distance (negative inside) of the exact primitives in local space.
inline float primitiveDistance(const SdfOp& f, render::float3 q) {
    switch (f.kind) {
    case SdfKind::RoundedBox: {
        const float r = f.radius;
        const render::float3 d{std::abs(q.x) - (.5f * f.size.x - r), std::abs(q.y) - (.5f * f.size.y - r),
                               std::abs(q.z) - (.5f * f.size.z - r)};
        const render::float3 o{std::max(d.x, 0.f), std::max(d.y, 0.f), std::max(d.z, 0.f)};
        return len3(o) + std::min(std::max({d.x, d.y, d.z}), 0.f) - r;
    }
    case SdfKind::Capsule: {
        const float h = .5f * f.size.y, y = q.y - std::clamp(q.y, -h, h);
        return len3({q.x, y, q.z}) - f.radius;
    }
    case SdfKind::Torus: return len2(len2(q.x, q.z) - f.radius, q.y) - f.radius2;
    case SdfKind::Cone: {   // capped cone: base radius at -h, top radius (radius2) at +h
        const float h = .5f * f.size.y, r1 = f.radius, r2 = f.radius2;
        const float qx = len2(q.x, q.z), qy = q.y;
        const float k1x = r2, k1y = h, k2x = r2 - r1, k2y = 2 * h;
        const float cax = qx - std::min(qx, qy < 0 ? r1 : r2), cay = std::abs(qy) - h;
        const float t = std::clamp(((k1x - qx) * k2x + (k1y - qy) * k2y) / (k2x * k2x + k2y * k2y), 0.f, 1.f);
        const float cbx = qx - k1x + k2x * t, cby = qy - k1y + k2y * t;
        const float s = (cbx < 0 && cay < 0) ? -1.f : 1.f;
        return s * std::sqrt(std::min(cax * cax + cay * cay, cbx * cbx + cby * cby));
    }
    case SdfKind::Ellipsoid: {   // bound, not exact
        const render::float3 r{.5f * f.size.x, .5f * f.size.y, .5f * f.size.z};
        const float k0 = len3({q.x / r.x, q.y / r.y, q.z / r.z});
        const float k1 = len3({q.x / (r.x * r.x), q.y / (r.y * r.y), q.z / (r.z * r.z)});
        return k1 > 0 ? k0 * (k0 - 1) / k1 : -std::min({r.x, r.y, r.z});
    }
    case SdfKind::Plane: return q.y;
    case SdfKind::MeshDistance: {
        const int side = f.dimension;
        const float extent = f.gridSpacing * float(side - 1);
        const render::float3 g{(q.x - f.gridOrigin.x) / f.gridSpacing, (q.y - f.gridOrigin.y) / f.gridSpacing,
                               (q.z - f.gridOrigin.z) / f.gridSpacing};
        // Outside the baked lattice add the distance to it, so the field stays a distance bound.
        const render::float3 c{std::clamp(q.x, f.gridOrigin.x, f.gridOrigin.x + extent),
                               std::clamp(q.y, f.gridOrigin.y, f.gridOrigin.y + extent),
                               std::clamp(q.z, f.gridOrigin.z, f.gridOrigin.z + extent)};
        return trilinear(f.grid, side, g.x, g.y, g.z) + len3(q - c);
    }
    default: return 0;
    }
}
} // namespace sdf_detail

// Value (positive inside) of the last operation at p.
inline float evaluateSdf(const SdfProgram& program, render::float3 p) {
    using namespace sdf_detail;
    std::array<float, kSdfMaxFields> values{};
    const auto& fields = program.ops;
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto& f = fields[i];
        float& v = values[i];
        switch (f.kind) {
        case SdfKind::Sphere: { const auto q = localPoint(f, p); v = f.radius - render::length(q); break; }
        case SdfKind::Box: {
            const auto q = localPoint(f, p);
            v = std::min({.5f * f.size.x - std::abs(q.x), .5f * f.size.y - std::abs(q.y), .5f * f.size.z - std::abs(q.z)});
            break;
        }
        case SdfKind::Cylinder: {
            const auto q = localPoint(f, p);
            v = std::min(f.radius - std::hypot(q.x, q.z), .5f * f.size.y - std::abs(q.y));
            break;
        }
        case SdfKind::Union: v = std::max(values[f.left], values[f.right]); break;
        case SdfKind::Intersect: v = std::min(values[f.left], values[f.right]); break;
        case SdfKind::Subtract: v = std::min(values[f.left], -values[f.right]); break;
        case SdfKind::Density: {
            const auto q = p - f.center;
            const render::float3 uv{q.x / f.size.x + .5f, q.y / f.size.y + .5f, q.z / f.size.z + .5f};
            const float boundary = std::min({uv.x, uv.y, uv.z, 1 - uv.x, 1 - uv.y, 1 - uv.z});
            const float scale = float(f.dimension - 1);
            v = std::min(boundary, trilinear(f.texels, f.dimension, uv.x * scale, uv.y * scale, uv.z * scale) / 255.f - f.threshold);
            break;
        }
        case SdfKind::Noise: {
            using namespace lib::algorithms;
            const auto q = p - f.center;
            auto coord = [&](float c) { return std::llround(double(c) * f.frequency * noiseOne); };
            const auto n = periodicValueNoise<3>({coord(q.x), coord(q.y), coord(q.z)}, uint64_t(f.seed));
            if (!n) throw std::runtime_error("modeling: noise sample outside coordinate range");
            v = (f.left >= 0 ? values[f.left] : 0.f) + f.amplitude * float(*n) / float(noiseOne);
            break;
        }
        case SdfKind::RoundedBox: case SdfKind::Capsule: case SdfKind::Torus: case SdfKind::Cone:
        case SdfKind::Ellipsoid: case SdfKind::Plane: case SdfKind::MeshDistance:
            v = -primitiveDistance(f, localPoint(f, p));
            break;
        case SdfKind::SmoothUnion: v = -smin(-values[f.left], -values[f.right], f.k); break;
        case SdfKind::SmoothIntersect: v = smin(values[f.left], values[f.right], f.k); break;
        case SdfKind::SmoothSubtract: v = smin(values[f.left], -values[f.right], f.k); break;
        case SdfKind::Shell: v = .5f * f.radius2 - std::abs(values[f.left]); break;   // radius2: wall thickness
        case SdfKind::Offset: v = values[f.left] + f.radius; break;   // radius: inflation (negative shrinks)
        }
    }
    return fields.empty() ? 0.f : values[fields.size() - 1];
}

// CPU reference of the GPU twin (GpuSdfField.h): values of nodes [first, first + count) of an nx x ny x nz lattice,
// x fastest, node (x, y, z) at origin + (x, y, z) * step (volumeCsgGeometry's lo + x * step). closeBoundary: face nodes take min(0, value).
inline std::vector<float> sampleSdfLattice(const SdfProgram& program, render::float3 origin, render::float3 step,
                                           std::array<uint32_t, 3> dims, uint32_t first, uint32_t count,
                                           bool closeBoundary = false) {
    std::vector<float> out(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t node = first + i;
        const uint32_t x = node % dims[0], y = (node / dims[0]) % dims[1], z = node / (dims[0] * dims[1]);
        const render::float3 p{origin.x + float(x) * step.x, origin.y + float(y) * step.y, origin.z + float(z) * step.z};
        out[i] = evaluateSdf(program, p);
        if (closeBoundary && (!x || !y || !z || x == dims[0] - 1 || y == dims[1] - 1 || z == dims[2] - 1)) out[i] = std::min(0.f, out[i]);
    }
    return out;
}

} // namespace aiverse::modeling
