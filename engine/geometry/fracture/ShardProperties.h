#pragma once
// AIVERSE mesh-fracture: analytical mass/volume/centroid/inertia integration,
// tight OBB fitting, exact integer 3D convex hulls, and optional V-HACD decomposition.
// Reuses SPATIUM OrientedBox.h, ConvexHull3.h, and ConvexDecomposition.h.
// Zero dependency on engine/render.

#include "MeshFractureTypes.h"
#include "engine/spatial/ConvexDecomposition.h"
#include "engine/spatial/ConvexHull3.h"
#include "engine/spatial/OrientedBox.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace aiverse::geometry::fracture {

// Computes signed volume, surface area, centroid, analytical inertia tensor, AABB,
// and tight oriented bounding box (via SPATIUM fitOrientedBox) for a shard mesh.
// Optional `obbPointsOverride` lets callers pass exact convex-hull vertices (same OBB, 10-30x faster).
inline ShardMassProps computeShardMassProps(const SplitMesh& mesh,
                                            float density = 1000.f,
                                            bool fitObb = true,
                                            std::span<const Vec3f> obbPointsOverride = {}) {
    ShardMassProps out{};
    if (mesh.empty() || !mesh.valid()) {
        return out;
    }

    Vec3f mn{std::numeric_limits<float>::infinity(),
             std::numeric_limits<float>::infinity(),
             std::numeric_limits<float>::infinity()};
    Vec3f mx{-mn[0], -mn[1], -mn[2]};
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            mn[size_t(a)] = std::min(mn[size_t(a)], v.pos[size_t(a)]);
            mx[size_t(a)] = std::max(mx[size_t(a)], v.pos[size_t(a)]);
        }
    }
    out.aabbMin = mn;
    out.aabbMax = mx;
    const Vec3f ref{
        0.5f * (mn[0] + mx[0]),
        0.5f * (mn[1] + mx[1]),
        0.5f * (mn[2] + mx[2])
    };

    double vol6Sum = 0.0;
    double area2Sum = 0.0;
    std::array<double, 3> cmAcc{0.0, 0.0, 0.0};
    double cov[3][3] = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};

    const std::size_t triCount = mesh.triangleCount();
    for (std::size_t t = 0; t < triCount; ++t) {
        const Vec3f& p0 = mesh.vertices[mesh.indices[3u * t + 0u]].pos;
        const Vec3f& p1 = mesh.vertices[mesh.indices[3u * t + 1u]].pos;
        const Vec3f& p2 = mesh.vertices[mesh.indices[3u * t + 2u]].pos;

        const double a[3] = {double(p0[0]) - ref[0], double(p0[1]) - ref[1], double(p0[2]) - ref[2]};
        const double b[3] = {double(p1[0]) - ref[0], double(p1[1]) - ref[1], double(p1[2]) - ref[2]};
        const double c[3] = {double(p2[0]) - ref[0], double(p2[1]) - ref[1], double(p2[2]) - ref[2]};

        const double e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const double e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const double cr[3] = {
            e1[1] * e2[2] - e1[2] * e2[1],
            e1[2] * e2[0] - e1[0] * e2[2],
            e1[0] * e2[1] - e1[1] * e2[0]
        };
        area2Sum += std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);

        const double bx[3] = {
            b[1] * c[2] - b[2] * c[1],
            b[2] * c[0] - b[0] * c[2],
            b[0] * c[1] - b[1] * c[0]
        };
        const double v6 = a[0] * bx[0] + a[1] * bx[1] + a[2] * bx[2];
        vol6Sum += v6;
        for (int i = 0; i < 3; ++i) {
            cmAcc[size_t(i)] += v6 * (a[i] + b[i] + c[i]);
            for (int j = i; j < 3; ++j) {
                cov[i][j] += (v6 / 120.0) * (
                    2.0 * (a[i] * a[j] + b[i] * b[j] + c[i] * c[j]) +
                    a[i] * b[j] + b[i] * a[j] +
                    b[i] * c[j] + c[i] * b[j] +
                    c[i] * a[j] + a[i] * c[j]);
            }
        }
    }
    cov[1][0] = cov[0][1];
    cov[2][0] = cov[0][2];
    cov[2][1] = cov[1][2];

    out.surfaceArea = static_cast<float>(0.5 * area2Sum);
    const double signedVol = vol6Sum / 6.0;
    out.signedVolume = static_cast<float>(signedVol);
    const double rho = (std::isfinite(density) && density > 0.f) ? double(density) : 1000.0;

    if (std::fabs(signedVol) > 1e-12) {
        const double inv4Vol6 = 1.0 / (4.0 * vol6Sum);
        const double d[3] = {cmAcc[0] * inv4Vol6, cmAcc[1] * inv4Vol6, cmAcc[2] * inv4Vol6};
        out.centroid = {
            static_cast<float>(double(ref[0]) + d[0]),
            static_cast<float>(double(ref[1]) + d[1]),
            static_cast<float>(double(ref[2]) + d[2])
        };
        const double absVol = std::fabs(signedVol);
        out.mass = static_cast<float>(absVol * rho);
        const double sign = (signedVol >= 0.0) ? 1.0 : -1.0;

        // Shift covariance to centroid via parallel-axis theorem.
        double ccm[3][3]{};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                ccm[i][j] = sign * (cov[i][j] - signedVol * d[i] * d[j]);
            }
        }
        out.inertia = {
            static_cast<float>(std::max(0.0, rho * (ccm[1][1] + ccm[2][2]))),
            static_cast<float>(std::max(0.0, rho * (ccm[0][0] + ccm[2][2]))),
            static_cast<float>(std::max(0.0, rho * (ccm[0][0] + ccm[1][1]))),
            static_cast<float>(-rho * ccm[0][1]),
            static_cast<float>(-rho * ccm[0][2]),
            static_cast<float>(-rho * ccm[1][2])
        };
    } else {
        // Fallback for degenerate / open sheets: box approximation from AABB.
        out.centroid = ref;
        const double sx = std::max(1e-4, double(mx[0] - mn[0]));
        const double sy = std::max(1e-4, double(mx[1] - mn[1]));
        const double sz = std::max(1e-4, double(mx[2] - mn[2]));
        const double m = sx * sy * sz * rho;
        out.mass = static_cast<float>(m);
        out.inertia = {
            static_cast<float>((m / 12.0) * (sy * sy + sz * sz)),
            static_cast<float>((m / 12.0) * (sx * sx + sz * sz)),
            static_cast<float>((m / 12.0) * (sx * sx + sy * sy)),
            0.f, 0.f, 0.f
        };
    }

    // Default OBB from AABB, then refine with SPATIUM fitOrientedBox.
    out.obb.center = ref;
    out.obb.axes = {{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
    out.obb.halfExtents = {
        0.5f * (mx[0] - mn[0]),
        0.5f * (mx[1] - mn[1]),
        0.5f * (mx[2] - mn[2])
    };
    if (fitObb && (obbPointsOverride.size() >= 3u || mesh.vertices.size() >= 3u)) {
        spatial::OrientedBox<float> fitted{};
        bool ok = false;
        if (obbPointsOverride.size() >= 3u) {
            ok = spatial::fitOrientedBox<float>(obbPointsOverride, fitted);
        } else {
            std::vector<std::array<float, 3>> pts;
            pts.reserve(mesh.vertices.size());
            for (const auto& v : mesh.vertices) {
                pts.push_back(v.pos);
            }
            ok = spatial::fitOrientedBox<float>(pts, fitted);
        }
        if (ok) {
            out.obb.center = fitted.center;
            out.obb.axes = fitted.axes;
            out.obb.halfExtents = fitted.halfExtents;
        }
    }
    return out;
}

// Builds an exact deterministic 3D convex hull using SPATIUM quickhull3 (engine/spatial/ConvexHull3.h).
inline ShardConvexHull computeShardConvexHull(const SplitMesh& mesh) {
    ShardConvexHull out{};
    if (mesh.vertices.size() < 4u || !mesh.valid()) {
        return out;
    }

    Vec3f mn = mesh.vertices[0].pos;
    Vec3f mx = mn;
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            mn[size_t(a)] = std::min(mn[size_t(a)], v.pos[size_t(a)]);
            mx[size_t(a)] = std::max(mx[size_t(a)], v.pos[size_t(a)]);
        }
    }
    const double cx = 0.5 * (double(mn[0]) + double(mx[0]));
    const double cy = 0.5 * (double(mn[1]) + double(mx[1]));
    const double cz = 0.5 * (double(mn[2]) + double(mx[2]));
    const double maxHalf = std::max({
        0.5 * (double(mx[0]) - double(mn[0])),
        0.5 * (double(mx[1]) - double(mn[1])),
        0.5 * (double(mx[2]) - double(mn[2]))
    });
    if (maxHalf <= 1e-8) {
        return out;
    }

    // Quantize cleanly inside [-kHullCoordLimit / 2, +kHullCoordLimit / 2] for exact int64 orient.
    constexpr double kQuantMax = double(spatial::kHullCoordLimit / 2);
    const double scale = kQuantMax / maxHalf;
    const double invScale = maxHalf / kQuantMax;

    std::vector<spatial::HullPoint> qpts;
    qpts.reserve(mesh.vertices.size());
    for (const auto& v : mesh.vertices) {
        const auto q = [&](double val, double center) -> int32_t {
            const double scaled = std::clamp((val - center) * scale, -kQuantMax, kQuantMax);
            return static_cast<int32_t>(std::llround(scaled));
        };
        qpts.push_back({q(v.pos[0], cx), q(v.pos[1], cy), q(v.pos[2], cz)});
    }
    std::sort(qpts.begin(), qpts.end());
    qpts.erase(std::unique(qpts.begin(), qpts.end()), qpts.end());
    if (qpts.size() < 4u) {
        return out;
    }

    const spatial::ConvexHull3 hull = spatial::quickhull3(qpts);
    if (hull.flat || hull.vertices.size() < 4u || hull.faces.size() < 4u) {
        return out;
    }

    std::vector<uint32_t> remap(qpts.size(), UINT32_MAX);
    out.vertices.reserve(hull.vertices.size());
    for (uint32_t vi : hull.vertices) {
        remap[vi] = static_cast<uint32_t>(out.vertices.size());
        out.vertices.push_back({
            static_cast<float>(cx + double(qpts[vi][0]) * invScale),
            static_cast<float>(cy + double(qpts[vi][1]) * invScale),
            static_cast<float>(cz + double(qpts[vi][2]) * invScale)
        });
    }
    out.faces.reserve(hull.faces.size());
    for (const auto& f : hull.faces) {
        out.faces.push_back({remap[f[0]], remap[f[1]], remap[f[2]]});
    }
    return out;
}

// Optional concave convex decomposition via SPATIUM voxelizeSolid + decomposeVoxels.
inline std::vector<ShardConvexHull> computeShardConvexDecomposition(
    const SplitMesh& mesh,
    uint32_t voxelResolution = 16u,
    uint32_t maxHulls = 8u) {
    std::vector<ShardConvexHull> result;
    if (mesh.empty() || !mesh.valid()) {
        return result;
    }
    const uint32_t res = std::clamp(voxelResolution, 4u, 64u);
    Vec3f mn = mesh.vertices[0].pos;
    Vec3f mx = mn;
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            mn[size_t(a)] = std::min(mn[size_t(a)], v.pos[size_t(a)]);
            mx[size_t(a)] = std::max(mx[size_t(a)], v.pos[size_t(a)]);
        }
    }
    const float maxExtent = std::max({mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]});
    if (maxExtent <= 1e-6f) {
        return result;
    }
    const float voxelSize = maxExtent / float(res);
    spatial::VoxelGrid grid{};
    grid.voxel = voxelSize;
    grid.origin = {mn[0] - voxelSize * 0.5f, mn[1] - voxelSize * 0.5f, mn[2] - voxelSize * 0.5f};
    grid.nx = std::max(2u, static_cast<uint32_t>(std::ceil((mx[0] - mn[0]) / voxelSize)) + 1u);
    grid.ny = std::max(2u, static_cast<uint32_t>(std::ceil((mx[1] - mn[1]) / voxelSize)) + 1u);
    grid.nz = std::max(2u, static_cast<uint32_t>(std::ceil((mx[2] - mn[2]) / voxelSize)) + 1u);

    std::vector<std::array<float, 3>> positions;
    positions.reserve(mesh.vertices.size());
    for (const auto& v : mesh.vertices) {
        positions.push_back(v.pos);
    }
    const spatial::SnappedMesh snapped = spatial::snapMeshToVoxels(positions, mesh.indices, grid);
    spatial::voxelizeSolid(snapped, grid);

    spatial::ConvexDecompositionParams params{};
    params.maxHulls = std::max(1u, maxHulls);
    const auto parts = spatial::decomposeVoxels(grid, params);
    result.reserve(parts.size());
    for (const auto& p : parts) {
        ShardConvexHull hull{};
        hull.vertices = p.vertices;
        hull.faces = p.faces;
        if (hull.valid()) {
            result.push_back(std::move(hull));
        }
    }
    return result;
}

inline void populateShardProperties(ShardOutput& shard,
                                    float density = 1000.f,
                                    bool computeHull = true,
                                    bool fitObb = true) {
    if (computeHull) {
        shard.convexHull = computeShardConvexHull(shard.mesh);
    }
    const std::span<const Vec3f> hullPts = shard.convexHull.valid()
        ? std::span<const Vec3f>(shard.convexHull.vertices)
        : std::span<const Vec3f>{};
    shard.props = computeShardMassProps(shard.mesh, density, fitObb, hullPts);
}

} // namespace aiverse::geometry::fracture
