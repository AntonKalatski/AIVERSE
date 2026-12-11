#pragma once
// AIVERSE mesh-fracture: deterministic 2D radial glass shatter (via SPATIUM Delaunay2)
// and 3D volumetric Voronoi fracture (via SPATIUM DelaunayTetrahedralization + MeshPlaneSlicer).
// Zero dependency on engine/render.

#include "MeshPlaneSlicer.h"
#include "ShardProperties.h"
#include "engine/spatial/Delaunay2.h"
#include "engine/spatial/Tetrahedralization.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

namespace voronoi_detail {

inline void computeMeshAabb(const SplitMesh& mesh, Vec3f& mn, Vec3f& mx) noexcept {
    mn = mesh.vertices[0].pos;
    mx = mn;
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            mn[size_t(a)] = std::min(mn[size_t(a)], v.pos[size_t(a)]);
            mx[size_t(a)] = std::max(mx[size_t(a)], v.pos[size_t(a)]);
        }
    }
}

inline bool aabbsTouch(const Vec3f& aMin, const Vec3f& aMax,
                       const Vec3f& bMin, const Vec3f& bMax,
                       float tol) noexcept {
    return aMin[0] <= bMax[0] + tol && bMin[0] <= aMax[0] + tol &&
           aMin[1] <= bMax[1] + tol && bMin[1] <= aMax[1] + tol &&
           aMin[2] <= bMax[2] + tol && bMin[2] <= aMax[2] + tol;
}

inline bool isBorderShard(const Vec3f& shardMin,
                          const Vec3f& shardMax,
                          const Vec3f& parentMin,
                          const Vec3f& parentMax,
                          int thinAxis,
                          float margin) noexcept {
    for (int a = 0; a < 3; ++a) {
        if (a == thinAxis) continue;
        if (shardMin[size_t(a)] <= parentMin[size_t(a)] + margin ||
            shardMax[size_t(a)] >= parentMax[size_t(a)] - margin) {
            return true;
        }
    }
    return false;
}

inline std::vector<Vec3f> generateRadialGlassSites(const Vec3f& mn,
                                                   const Vec3f& mx,
                                                   int thinAxis,
                                                   const VoronoiFractureParams& params) {
    const int uAxis = (thinAxis + 1) % 3;
    const int vAxis = (thinAxis + 2) % 3;
    const float midN = 0.5f * (mn[size_t(thinAxis)] + mx[size_t(thinAxis)]);

    float cu = 0.5f * (mn[size_t(uAxis)] + mx[size_t(uAxis)]);
    float cv = 0.5f * (mn[size_t(vAxis)] + mx[size_t(vAxis)]);
    if (params.hasImpactFocus) {
        cu = std::clamp(params.impactPoint[size_t(uAxis)], mn[size_t(uAxis)], mx[size_t(uAxis)]);
        cv = std::clamp(params.impactPoint[size_t(vAxis)], mn[size_t(vAxis)], mx[size_t(vAxis)]);
    }

    const float spanU = std::max(1e-4f, mx[size_t(uAxis)] - mn[size_t(uAxis)]);
    const float spanV = std::max(1e-4f, mx[size_t(vAxis)] - mn[size_t(vAxis)]);
    const float maxR = std::hypot(spanU, spanV) * 0.62f;

    const uint32_t rings = std::clamp(params.radialRings, 1u, 12u);
    const uint32_t spokes = std::clamp(params.radialSpokes, 3u, 32u);
    const uint32_t maxCells = std::clamp(params.budgets.maxVoronoiCells, 2u, 256u);
    const float jitter = std::clamp(params.radialJitter, 0.f, 0.45f);

    detail::FractureRng rng(params.seed, 0x243f6a8885a308d3ull);
    std::vector<Vec3f> sites;
    sites.reserve(std::min<std::size_t>(maxCells, std::size_t(rings) * spokes + 1u));

    auto pushSite = [&](float u, float v) {
        if (sites.size() >= maxCells) return;
        Vec3f s{};
        s[size_t(thinAxis)] = midN;
        s[size_t(uAxis)] = std::clamp(u, mn[size_t(uAxis)] + spanU * 0.01f, mx[size_t(uAxis)] - spanU * 0.01f);
        s[size_t(vAxis)] = std::clamp(v, mn[size_t(vAxis)] + spanV * 0.01f, mx[size_t(vAxis)] - spanV * 0.01f);
        for (const auto& prev : sites) {
            if (detail::vLenSq(detail::vSub(prev, s)) < 1e-8f) return;
        }
        sites.push_back(s);
    };

    // Center impact shard.
    pushSite(cu, cv);
    constexpr float kTwoPi = 6.28318530717958647692f;
    const float baseAngleOffset = rng.range(0.f, kTwoPi);

    for (uint32_t r = 1u; r <= rings && sites.size() < maxCells; ++r) {
        // Quadratic radial spacing: dense shards near impact, wider shards near the frame.
        const float frac = float(r) / float(rings);
        const float radius = maxR * (0.14f + 0.86f * frac * frac);
        const float ringPhase = baseAngleOffset + ((r & 1u) ? (kTwoPi / float(spokes * 2u)) : 0.f);
        for (uint32_t s = 0u; s < spokes && sites.size() < maxCells; ++s) {
            const float angStep = kTwoPi / float(spokes);
            const float ang = ringPhase + float(s) * angStep + rng.range(-jitter, jitter) * angStep;
            const float rr = radius * (1.f + rng.range(-jitter, jitter));
            pushSite(cu + std::cos(ang) * rr, cv + std::sin(ang) * rr);
        }
    }
    return sites;
}

inline std::vector<Vec3f> generateVolumetricSites(const Vec3f& mn,
                                                  const Vec3f& mx,
                                                  const VoronoiFractureParams& params) {
    const uint32_t targetCount = std::clamp(
        params.cellCount, 2u, std::clamp(params.budgets.maxVoronoiCells, 2u, 256u));
    detail::FractureRng rng(params.seed, 0x9e3779b97f4a7c15ull);

    const Vec3f size = detail::vSub(mx, mn);
    const Vec3f pad{size[0] * 0.02f, size[1] * 0.02f, size[2] * 0.02f};
    const Vec3f lo = detail::vAdd(mn, pad);
    const Vec3f hi = detail::vSub(mx, pad);
    const float conc = params.hasImpactFocus ? std::clamp(params.impactConcentration, 0.f, 1.f) : 0.f;
    const float rad = std::max(params.impactRadius, 1e-3f);

    std::vector<Vec3f> sites;
    sites.reserve(targetCount);
    uint32_t attempts = targetCount * 8u + 32u;

    while (sites.size() < targetCount && attempts-- > 0u) {
        Vec3f p{};
        const bool useImpact = params.hasImpactFocus && (rng.nextFloat01() < conc);
        if (useImpact) {
            // Rejection-free spherical radial distribution concentrated near impactPoint.
            const float z = rng.range(-1.f, 1.f);
            const float phi = rng.range(0.f, 6.28318530717958647692f);
            const float rxy = std::sqrt(std::max(0.f, 1.f - z * z));
            const float dist = rad * (rng.nextFloat01() * rng.nextFloat01());
            p = {
                std::clamp(params.impactPoint[0] + rxy * std::cos(phi) * dist, lo[0], hi[0]),
                std::clamp(params.impactPoint[1] + z * dist, lo[1], hi[1]),
                std::clamp(params.impactPoint[2] + rxy * std::sin(phi) * dist, lo[2], hi[2])
            };
        } else {
            p = {rng.range(lo[0], hi[0]), rng.range(lo[1], hi[1]), rng.range(lo[2], hi[2])};
        }
        bool tooClose = false;
        for (const auto& prev : sites) {
            if (detail::vLenSq(detail::vSub(prev, p)) < 1e-8f) {
                tooClose = true;
                break;
            }
        }
        if (!tooClose) {
            sites.push_back(p);
        }
    }
    return sites;
}

// Builds exact 2D Voronoi neighbor adjacency via SPATIUM Delaunay2.
inline std::vector<std::vector<uint32_t>> buildNeighbors2D(const std::vector<Vec3f>& sites,
                                                           int uAxis,
                                                           int vAxis,
                                                           const Vec3f& mn,
                                                           const Vec3f& mx) {
    const std::size_t n = sites.size();
    std::vector<std::vector<uint32_t>> nb(n);
    if (n < 2u) return nb;
    if (n == 2u) {
        nb[0].push_back(1u);
        nb[1].push_back(0u);
        return nb;
    }

    const double cu = 0.5 * (double(mn[size_t(uAxis)]) + double(mx[size_t(uAxis)]));
    const double cv = 0.5 * (double(mn[size_t(vAxis)]) + double(mx[size_t(vAxis)]));
    const double half = std::max(0.5 * (double(mx[size_t(uAxis)]) - double(mn[size_t(uAxis)])),
                                 0.5 * (double(mx[size_t(vAxis)]) - double(mn[size_t(vAxis)])));
    if (half <= 1e-8) {
        return nb;
    }

    constexpr double kLimit = double(spatial::kDelaunayCoordLimit / 2);
    const double scale = kLimit / half;
    std::vector<spatial::DelaunayPoint> qpts(n);
    for (std::size_t i = 0; i < n; ++i) {
        qpts[i] = {
            static_cast<int32_t>(std::llround(std::clamp((double(sites[i][size_t(uAxis)]) - cu) * scale, -kLimit, kLimit))),
            static_cast<int32_t>(std::llround(std::clamp((double(sites[i][size_t(vAxis)]) - cv) * scale, -kLimit, kLimit)))
        };
    }

    spatial::Delaunay2 del;
    del.build(qpts);
    nb = del.neighbors();
    // Fallback if all sites were collinear (no triangles formed).
    bool anyEdge = false;
    for (const auto& list : nb) {
        if (!list.empty()) {
            anyEdge = true;
            break;
        }
    }
    if (!anyEdge) {
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = 0; j < n; ++j) {
                if (i != j) nb[i].push_back(static_cast<uint32_t>(j));
            }
        }
    }
    return nb;
}

// Builds exact 3D Voronoi neighbor adjacency via SPATIUM DelaunayTetrahedralization.
// Falls back cleanly to 2D Delaunay or all-pairs if sites are coplanar/fewer than 4.
inline std::vector<std::vector<uint32_t>> buildNeighbors3D(const std::vector<Vec3f>& sites,
                                                           const Vec3f& mn,
                                                           const Vec3f& mx) {
    const std::size_t n = sites.size();
    std::vector<std::vector<uint32_t>> nb(n);
    if (n < 2u) return nb;

    if (n >= 4u) {
        spatial::DelaunayTetrahedralization tet;
        if (tet.build(sites) == spatial::DelaunayTetrahedralization::Status::Ok &&
            !tet.tetrahedra().empty()) {
            for (const auto& t : tet.tetrahedra()) {
                for (int i = 0; i < 4; ++i) {
                    for (int j = i + 1; j < 4; ++j) {
                        const uint32_t a = t.v[size_t(i)];
                        const uint32_t b = t.v[size_t(j)];
                        if (a < n && b < n && a != b) {
                            nb[a].push_back(b);
                            nb[b].push_back(a);
                        }
                    }
                }
            }
            for (auto& list : nb) {
                std::sort(list.begin(), list.end());
                list.erase(std::unique(list.begin(), list.end()), list.end());
            }
            return nb;
        }
    }

    // Coplanar / thin slab or <4 sites: use 2D Delaunay on the two widest axes.
    const Vec3f size = detail::vSub(mx, mn);
    int thinAxis = 0;
    if (size[1] < size[size_t(thinAxis)]) thinAxis = 1;
    if (size[2] < size[size_t(thinAxis)]) thinAxis = 2;
    return buildNeighbors2D(sites, (thinAxis + 1) % 3, (thinAxis + 2) % 3, mn, mx);
}

} // namespace voronoi_detail

// Fractures `input` into Voronoi shards using either 2D radial glass shatter or 3D volumetric
// Voronoi cells. Uses SPATIUM Delaunay2 / DelaunayTetrahedralization for exact dual adjacency,
// MeshPlaneSlicer for watertight clipping + interior caps, and ShardProperties for physics data.
inline VoronoiFractureResult fractureMeshVoronoi(const SplitMesh& input,
                                                 const VoronoiFractureParams& params = {}) {
    VoronoiFractureResult result{};
    if (input.empty() || !input.valid()) {
        return result;
    }

    Vec3f parentMin{}, parentMax{};
    voronoi_detail::computeMeshAabb(input, parentMin, parentMax);
    const Vec3f parentSize = detail::vSub(parentMax, parentMin);

    int thinAxis = params.paneThinAxis;
    if (thinAxis < 0 || thinAxis > 2) {
        thinAxis = 0;
        if (parentSize[1] < parentSize[size_t(thinAxis)]) thinAxis = 1;
        if (parentSize[2] < parentSize[size_t(thinAxis)]) thinAxis = 2;
    }

    const bool isRadial = (params.style == FractureStyle::RadialGlass);
    result.sites = isRadial
        ? voronoi_detail::generateRadialGlassSites(parentMin, parentMax, thinAxis, params)
        : voronoi_detail::generateVolumetricSites(parentMin, parentMax, params);

    if (result.sites.size() < 2u) {
        return result;
    }

    const std::size_t nSites = result.sites.size();
    const auto neighbors = isRadial
        ? voronoi_detail::buildNeighbors2D(
              result.sites, (thinAxis + 1) % 3, (thinAxis + 2) % 3, parentMin, parentMax)
        : voronoi_detail::buildNeighbors3D(result.sites, parentMin, parentMax);

    // Prebuild SPATIUM triangle hierarchy once for high-poly inputs where traversal amortizes build cost.
    spatial::FloatBoxHierarchy rootBvh;
    const spatial::FloatBoxHierarchy* rootBvhPtr = nullptr;
    if (input.triangleCount() >= 2048u) {
        slicer_detail::buildTriangleHierarchy(input, rootBvh);
        rootBvhPtr = &rootBvh;
    }

    uint32_t nextShardId = 1u;
    std::vector<std::vector<std::size_t>> cellToShardIndices(nSites);
    const float eps = std::max(params.budgets.epsilon, 1e-7f);
    slicer_detail::SlicerScratch scratch;

    for (std::size_t i = 0; i < nSites; ++i) {
        const auto& nb = neighbors[i];
        if (nb.empty()) continue;

        // Build bisector planes for every Delaunay neighbor of site `i`.
        struct BisectorCand {
            CutPlane plane{};
            float distSq = 0.f;
            uint32_t nbIdx = 0u;
            bool picked = false;
        };
        std::vector<BisectorCand> cands;
        cands.reserve(nb.size());
        for (uint32_t j : nb) {
            Vec3f diff = detail::vSub(result.sites[i], result.sites[j]);
            if (isRadial) {
                diff[size_t(thinAxis)] = 0.f;
            }
            const float d2 = detail::vLenSq(diff);
            if (d2 <= 1e-12f) continue;
            CutPlane bisector{};
            bisector.point = detail::vScale(detail::vAdd(result.sites[i], result.sites[j]), 0.5f);
            bisector.normal = detail::vScale(diff, 1.f / std::sqrt(d2));
            cands.push_back({bisector, d2, j, false});
        }
        if (cands.empty()) continue;
        std::sort(cands.begin(), cands.end(), [](const BisectorCand& a, const BisectorCand& b) {
            if (a.distSq != b.distSq) return a.distSq < b.distSq;
            return a.nbIdx < b.nbIdx;
        });

        // Slab-enclosing greedy ordering: pick closest plane first, then planes maximizing
        // angular spread (opposing/orthogonal slabs first) so the mesh shrinks 5-10x in 2-3 cuts
        // while keeping every intermediate mesh 100% closed and watertight!
        std::vector<CutPlane> cellPlanes;
        cellPlanes.reserve(cands.size());
        cellPlanes.push_back(cands[0].plane);
        cands[0].picked = true;
        while (cellPlanes.size() < cands.size()) {
            std::size_t bestIdx = cands.size();
            float bestScore = std::numeric_limits<float>::infinity();
            for (std::size_t c = 0u; c < cands.size(); ++c) {
                if (cands[c].picked) continue;
                float maxAlign = -1.f;
                for (const auto& chosen : cellPlanes) {
                    maxAlign = std::max(maxAlign, detail::vDot(cands[c].plane.normal, chosen.normal));
                }
                // Favor small max alignment (opposing/orthogonal) and close neighbors.
                const float score = maxAlign + 0.15f * std::sqrt(cands[c].distSq);
                if (score < bestScore) {
                    bestScore = score;
                    bestIdx = c;
                }
            }
            if (bestIdx == cands.size()) break;
            cands[bestIdx].picked = true;
            cellPlanes.push_back(cands[bestIdx].plane);
        }

        SplitMesh cellMesh;
        bool firstClip = true;
        for (const auto& bisector : cellPlanes) {
            if (firstClip) {
                (void)clipMeshToPositiveHalfSpaceOut(
                    input, cellMesh, bisector, params.capPolicy, params.budgets, rootBvhPtr, &scratch, true);
                firstClip = false;
            } else {
                (void)clipMeshToPositiveHalfSpace(
                    cellMesh, bisector, params.capPolicy, params.budgets, nullptr, &scratch, true);
            }
            if (cellMesh.empty()) break;
        }
        if (cellMesh.empty()) continue;

        std::vector<SplitMesh> parts;
        if (params.capPolicy.splitDisconnectedIslands) {
            parts = splitConnectedIslands(cellMesh, params.budgets.maxIslands, std::max(eps * 2.f, 1e-5f));
        } else {
            parts.push_back(std::move(cellMesh));
        }

        for (auto& part : parts) {
            if (part.empty()) continue;
            ShardOutput shard{};
            shard.shardId = nextShardId++;
            shard.cellIndex = static_cast<int32_t>(i);
            shard.positiveSide = true;
            shard.mesh = std::move(part);
            populateShardProperties(shard, params.density, params.computeConvexHulls, true);

            if (params.capPolicy.minShardVolume > 0.f &&
                std::fabs(shard.props.signedVolume) < params.capPolicy.minShardVolume) {
                continue;
            }
            if (params.keepBorderAnchored) {
                shard.anchored = voronoi_detail::isBorderShard(
                    shard.props.aabbMin, shard.props.aabbMax,
                    parentMin, parentMax,
                    isRadial ? thinAxis : -1,
                    params.anchorBorderMargin);
            }
            cellToShardIndices[i].push_back(result.shards.size());
            result.shards.push_back(std::move(shard));
        }
    }

    // Build deterministic contact adjacency pairs from Delaunay dual edges + touching AABBs.
    const float contactTol = std::max(eps * 8.f, 1e-3f);
    for (std::size_t i = 0; i < nSites; ++i) {
        for (uint32_t j : neighbors[i]) {
            if (j <= i) continue;
            for (std::size_t sa : cellToShardIndices[i]) {
                for (std::size_t sb : cellToShardIndices[j]) {
                    const auto& A = result.shards[sa];
                    const auto& B = result.shards[sb];
                    if (voronoi_detail::aabbsTouch(
                            A.props.aabbMin, A.props.aabbMax,
                            B.props.aabbMin, B.props.aabbMax, contactTol)) {
                        const uint32_t lo = std::min(A.shardId, B.shardId);
                        const uint32_t hi = std::max(A.shardId, B.shardId);
                        result.adjacencyPairs.emplace_back(lo, hi);
                        result.shards[sa].neighborShardIds.push_back(B.shardId);
                        result.shards[sb].neighborShardIds.push_back(A.shardId);
                    }
                }
            }
        }
    }
    std::sort(result.adjacencyPairs.begin(), result.adjacencyPairs.end());
    result.adjacencyPairs.erase(
        std::unique(result.adjacencyPairs.begin(), result.adjacencyPairs.end()),
        result.adjacencyPairs.end());
    for (auto& shard : result.shards) {
        std::sort(shard.neighborShardIds.begin(), shard.neighborShardIds.end());
        shard.neighborShardIds.erase(
            std::unique(shard.neighborShardIds.begin(), shard.neighborShardIds.end()),
            shard.neighborShardIds.end());
    }

    result.succeeded = !result.shards.empty();
    return result;
}

} // namespace aiverse::geometry::fracture
