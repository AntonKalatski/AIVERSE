#pragma once
// AIVERSE mesh-fracture: SPATIUM-accelerated exact half-space triangle mesh slicer
// with canonical edge-split caching (zero T-junctions) and automatic boundary capping.
// Reuses SPATIUM FloatBoxHierarchy (engine/spatial/FloatBoxHierarchy.h).
// Zero dependency on engine/render.

#include "MeshCapTriangulator.h"
#include "engine/spatial/FloatBoxHierarchy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

namespace slicer_detail {

// Classifies an AABB against a normalized plane:
// +1 = strictly positive (> +eps), -1 = strictly negative (< -eps), 0 = straddling.
inline int classifyAabbPlane(const std::array<float, 4>& lo,
                             const std::array<float, 4>& hi,
                             const CutPlane& plane,
                             float eps) noexcept {
    const Vec3f& n = plane.normal;
    // Extreme corners along plane normal.
    const Vec3f pMax{
        n[0] >= 0.f ? hi[0] : lo[0],
        n[1] >= 0.f ? hi[1] : lo[1],
        n[2] >= 0.f ? hi[2] : lo[2]
    };
    const Vec3f pMin{
        n[0] >= 0.f ? lo[0] : hi[0],
        n[1] >= 0.f ? lo[1] : hi[1],
        n[2] >= 0.f ? lo[2] : hi[2]
    };
    if (plane.signedDistance(pMin) > eps) return 1;
    if (plane.signedDistance(pMax) < -eps) return -1;
    return 0;
}

inline void buildTriangleHierarchy(const SplitMesh& mesh, spatial::FloatBoxHierarchy& bvh) {
    const std::size_t triCount = mesh.triangleCount();
    std::vector<std::array<float, 6>> boxes(triCount);
    for (std::size_t t = 0; t < triCount; ++t) {
        const Vec3f& a = mesh.vertices[mesh.indices[3u * t + 0u]].pos;
        const Vec3f& b = mesh.vertices[mesh.indices[3u * t + 1u]].pos;
        const Vec3f& c = mesh.vertices[mesh.indices[3u * t + 2u]].pos;
        for (int axis = 0; axis < 3; ++axis) {
            boxes[t][size_t(axis)] = std::min({a[size_t(axis)], b[size_t(axis)], c[size_t(axis)]});
            boxes[t][size_t(axis) + 3u] = std::max({a[size_t(axis)], b[size_t(axis)], c[size_t(axis)]});
        }
    }
    bvh.build(boxes, 8u);
}

// Canonical order-independent edge-plane split so adjacent faces sharing a hard-normal seam
// always compute bit-identical split positions (zero hairline cracks or T-junctions).
inline SplitVertex splitEdgeCanonical(const SplitVertex& a,
                                      const SplitVertex& b,
                                      double da,
                                      double db,
                                      SkinWeightTransfer skinMode) noexcept {
    const bool swapOrder = (b.pos < a.pos);
    const SplitVertex& u = swapOrder ? b : a;
    const SplitVertex& v = swapOrder ? a : b;
    const double du = swapOrder ? db : da;
    const double dv = swapOrder ? da : db;
    const double denom = du - dv;
    const double t = (std::fabs(denom) > 1e-18) ? std::clamp(du / denom, 0.0, 1.0) : 0.5;
    return detail::interpolateVertex(u, v, static_cast<float>(t), skinMode);
}

// Flat open-addressed uint64 -> uint32 hash map (zero per-edge heap allocations,
// lookup-only / never iterated -> 100% deterministic and ~5x faster than std::unordered_map).
struct FlatEdgeCache {
    static constexpr uint64_t kEmpty = UINT64_MAX;
    std::vector<uint64_t> keys;
    std::vector<uint32_t> vals;
    std::vector<uint32_t> usedSlots;
    std::size_t mask = 0u;

    void reset(std::size_t expectedEntries) {
        std::size_t cap = 64u;
        while (cap < expectedEntries * 4u) cap <<= 1u;
        if (keys.size() < cap) {
            keys.assign(cap, kEmpty);
            vals.assign(cap, 0u);
            mask = cap - 1u;
            usedSlots.clear();
        } else {
            for (uint32_t s : usedSlots) keys[s] = kEmpty;
            usedSlots.clear();
        }
    }

    static std::size_t hashKey(uint64_t k) noexcept {
        k ^= k >> 33u;
        k *= 0xff51afd7ed558ccdull;
        k ^= k >> 33u;
        return static_cast<std::size_t>(k);
    }

    void grow() {
        const std::size_t newCap = std::max<std::size_t>(keys.size() * 2u, 128u);
        std::vector<uint64_t> newKeys(newCap, kEmpty);
        std::vector<uint32_t> newVals(newCap, 0u);
        const std::size_t newMask = newCap - 1u;
        std::vector<uint32_t> newUsed;
        newUsed.reserve(usedSlots.size());
        for (uint32_t s : usedSlots) {
            const uint64_t k = keys[s];
            const uint32_t v = vals[s];
            std::size_t slot = hashKey(k) & newMask;
            while (newKeys[slot] != kEmpty) slot = (slot + 1u) & newMask;
            newKeys[slot] = k;
            newVals[slot] = v;
            newUsed.push_back(static_cast<uint32_t>(slot));
        }
        keys.swap(newKeys);
        vals.swap(newVals);
        usedSlots.swap(newUsed);
        mask = newMask;
    }

    bool find(uint64_t k, uint32_t& out) const noexcept {
        if (keys.empty()) return false;
        std::size_t slot = hashKey(k) & mask;
        while (keys[slot] != kEmpty) {
            if (keys[slot] == k) {
                out = vals[slot];
                return true;
            }
            slot = (slot + 1u) & mask;
        }
        return false;
    }

    void insert(uint64_t k, uint32_t v) {
        if ((usedSlots.size() + 1u) * 2u >= keys.size()) {
            grow();
        }
        std::size_t slot = hashKey(k) & mask;
        while (keys[slot] != kEmpty) slot = (slot + 1u) & mask;
        keys[slot] = k;
        vals[slot] = v;
        usedSlots.push_back(static_cast<uint32_t>(slot));
    }
};

struct HalfBuilder {
    SplitMesh mesh;
    std::vector<uint32_t> vertRemap;
    std::vector<uint32_t> touchedRemap;
    FlatEdgeCache edgeCache;
    uint32_t maxTriangles = 262144u;

    void init(std::size_t srcVertCount, std::size_t reserveTris, uint32_t triCap) {
        if (vertRemap.size() < srcVertCount) {
            vertRemap.assign(srcVertCount, UINT32_MAX);
        } else {
            for (uint32_t idx : touchedRemap) vertRemap[idx] = UINT32_MAX;
        }
        touchedRemap.clear();
        edgeCache.reset(std::min<std::size_t>(reserveTris, 512u));
        mesh.vertices.clear();
        mesh.indices.clear();
        mesh.triMaterialSlots.clear();
        mesh.triIsCap.clear();
        const std::size_t wantVerts = std::min<std::size_t>(srcVertCount, reserveTris * 2u + 16u);
        if (mesh.vertices.capacity() < wantVerts) mesh.vertices.reserve(wantVerts);
        if (mesh.indices.capacity() < reserveTris * 3u) mesh.indices.reserve(reserveTris * 3u);
        if (mesh.triMaterialSlots.capacity() < reserveTris) mesh.triMaterialSlots.reserve(reserveTris);
        if (mesh.triIsCap.capacity() < reserveTris) mesh.triIsCap.reserve(reserveTris);
        maxTriangles = triCap;
    }

    uint32_t mapOrig(uint32_t srcIdx, const SplitMesh& src) {
        uint32_t& slot = vertRemap[srcIdx];
        if (slot == UINT32_MAX) {
            slot = static_cast<uint32_t>(mesh.vertices.size());
            mesh.vertices.push_back(src.vertices[srcIdx]);
            touchedRemap.push_back(srcIdx);
        }
        return slot;
    }

    uint32_t getOrSplitEdge(uint32_t a,
                            uint32_t b,
                            double da,
                            double db,
                            const SplitMesh& src,
                            SkinWeightTransfer skinMode) {
        const uint64_t lo = std::min(a, b);
        const uint64_t hi = std::max(a, b);
        const uint64_t key = (lo << 32u) | hi;
        uint32_t existing = 0u;
        if (edgeCache.find(key, existing)) {
            return existing;
        }
        const uint32_t idx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(splitEdgeCanonical(src.vertices[a], src.vertices[b], da, db, skinMode));
        edgeCache.insert(key, idx);
        return idx;
    }

    void addTriangle(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t matSlot, uint8_t isCap) {
        if (i0 == i1 || i1 == i2 || i2 == i0) return;
        const auto k0 = detail::makePosKey(mesh.vertices[i0].pos, 100000.0);
        const auto k1 = detail::makePosKey(mesh.vertices[i1].pos, 100000.0);
        const auto k2 = detail::makePosKey(mesh.vertices[i2].pos, 100000.0);
        if (k0 == k1 || k1 == k2 || k2 == k0) return;
        if (mesh.triangleCount() >= maxTriangles) return;
        mesh.indices.push_back(i0);
        mesh.indices.push_back(i1);
        mesh.indices.push_back(i2);
        mesh.triMaterialSlots.push_back(matSlot);
        mesh.triIsCap.push_back(isCap);
    }

    void copyOriginalTriangle(const SplitMesh& src, std::size_t t) {
        if (mesh.triangleCount() >= maxTriangles) return;
        const uint32_t i0 = mapOrig(src.indices[3u * t + 0u], src);
        const uint32_t i1 = mapOrig(src.indices[3u * t + 1u], src);
        const uint32_t i2 = mapOrig(src.indices[3u * t + 2u], src);
        mesh.indices.push_back(i0);
        mesh.indices.push_back(i1);
        mesh.indices.push_back(i2);
        mesh.triMaterialSlots.push_back(src.triangleMaterial(t));
        mesh.triIsCap.push_back(src.triangleIsCap(t) ? 1u : 0u);
    }
};

// Clips one straddling triangle into whichever half-builders are non-null.
inline void clipTriangleToHalves(const SplitMesh& src,
                                 std::size_t t,
                                 const CutPlane& plane,
                                 const std::vector<double>& dists,
                                 const std::vector<int8_t>& sides,
                                 SkinWeightTransfer skinMode,
                                 HalfBuilder* posOut,
                                 HalfBuilder* negOut) {
    const uint32_t vi[3] = {
        src.indices[3u * t + 0u],
        src.indices[3u * t + 1u],
        src.indices[3u * t + 2u]
    };
    const int8_t s[3] = {sides[vi[0]], sides[vi[1]], sides[vi[2]]};
    const uint32_t mat = src.triangleMaterial(t);
    const uint8_t isCap = src.triangleIsCap(t) ? 1u : 0u;

    const bool hasPos = (s[0] > 0 || s[1] > 0 || s[2] > 0);
    const bool hasNeg = (s[0] < 0 || s[1] < 0 || s[2] < 0);

    if (!hasPos && !hasNeg) {
        // Coplanar triangle: assign to negative side if outward normal aligns with +plane.normal.
        const Vec3f e1 = detail::vSub(src.vertices[vi[1]].pos, src.vertices[vi[0]].pos);
        const Vec3f e2 = detail::vSub(src.vertices[vi[2]].pos, src.vertices[vi[0]].pos);
        const Vec3f fn = detail::vCross(e1, e2);
        if (detail::vDot(fn, plane.normal) >= 0.f) {
            if (negOut) negOut->copyOriginalTriangle(src, t);
        } else {
            if (posOut) posOut->copyOriginalTriangle(src, t);
        }
        return;
    }
    if (hasPos && !hasNeg) {
        if (posOut) posOut->copyOriginalTriangle(src, t);
        return;
    }
    if (hasNeg && !hasPos) {
        if (negOut) negOut->copyOriginalTriangle(src, t);
        return;
    }

    // Sutherland-Hodgman clip against both sides preserving exact CCW winding.
    auto emitSide = [&](HalfBuilder* out, int8_t keepSign) {
        if (!out) return;
        std::array<uint32_t, 4> poly{};
        std::size_t count = 0u;
        for (int i = 0; i < 3; ++i) {
            const int j = (i + 1) % 3;
            const uint32_t a = vi[i];
            const uint32_t b = vi[j];
            const int8_t sa = s[i] * keepSign;
            const int8_t sb = s[j] * keepSign;
            if (sa >= 0) {
                poly[count++] = out->mapOrig(a, src);
            }
            if ((sa > 0 && sb < 0) || (sa < 0 && sb > 0)) {
                poly[count++] = out->getOrSplitEdge(a, b, dists[a], dists[b], src, skinMode);
            }
        }
        if (count >= 3u) {
            out->addTriangle(poly[0], poly[1], poly[2], mat, isCap);
            if (count == 4u) {
                out->addTriangle(poly[0], poly[2], poly[3], mat, isCap);
            }
        }
    };

    emitSide(posOut, +1);
    emitSide(negOut, -1);
}

struct SlicerScratch {
    std::vector<double> dists;
    std::vector<int8_t> sides;
    HalfBuilder posBuilder;
};

inline void collectSideInternal(const SplitMesh& input,
                                const CutPlane& plane,
                                const spatial::FloatBoxHierarchy* bvh,
                                const CapPolicy& capPolicy,
                                const SplitBudgets& budgets,
                                HalfBuilder* posOut,
                                HalfBuilder* negOut,
                                bool& outAnyPos,
                                bool& outAnyNeg,
                                std::vector<double>* scratchDists = nullptr,
                                std::vector<int8_t>* scratchSides = nullptr) {
    const std::size_t vCount = input.vertices.size();
    const std::size_t triCount = input.triangleCount();
    const float eps = std::max(budgets.epsilon, 1e-7f);

    std::vector<double> localDists;
    std::vector<int8_t> localSides;
    auto& dists = scratchDists ? *scratchDists : localDists;
    auto& sides = scratchSides ? *scratchSides : localSides;
    dists.resize(vCount);
    sides.resize(vCount);
    outAnyPos = false;
    outAnyNeg = false;

    const double px = plane.point[0], py = plane.point[1], pz = plane.point[2];
    const double nx = plane.normal[0], ny = plane.normal[1], nz = plane.normal[2];
    for (std::size_t i = 0; i < vCount; ++i) {
        const auto& p = input.vertices[i].pos;
        const double d = (double(p[0]) - px) * nx + (double(p[1]) - py) * ny + (double(p[2]) - pz) * nz;
        dists[i] = d;
        if (d > double(eps)) {
            sides[i] = 1;
            outAnyPos = true;
        } else if (d < -double(eps)) {
            sides[i] = -1;
            outAnyNeg = true;
        } else {
            sides[i] = 0;
        }
    }

    // Fast exit: entire mesh lies strictly on one side (grazing or non-intersecting cut).
    if (!outAnyPos || !outAnyNeg) {
        if (outAnyPos && posOut) {
            posOut->mesh = input;
        } else if (outAnyNeg && negOut) {
            negOut->mesh = input;
        }
        return;
    }

    if (posOut) posOut->init(vCount, triCount / 2u + 32u, budgets.maxOutputTriangles);
    if (negOut) negOut->init(vCount, triCount / 2u + 32u, budgets.maxOutputTriangles);

    // Use SPATIUM FloatBoxHierarchy when available (skips non-straddling subtrees in bulk).
    if (bvh && !bvh->nodes.empty()) {
        auto copySubtree = [&](uint32_t nodeIdx, HalfBuilder* dst) {
            if (!dst) return;
            uint32_t stack[64];
            uint32_t top = 0u;
            stack[top++] = nodeIdx;
            while (top > 0u) {
                const auto& n = bvh->nodes[stack[--top]];
                if (n.info[2] == spatial::FloatBoxHierarchy::kLeaf) {
                    const uint32_t first = n.info[0];
                    const uint32_t count = n.info[1];
                    for (uint32_t k = 0; k < count; ++k) {
                        dst->copyOriginalTriangle(input, bvh->order[first + k]);
                    }
                } else {
                    if (top + 2u <= 64u) {
                        stack[top++] = n.info[2];
                        stack[top++] = n.info[3];
                    }
                }
            }
        };

        uint32_t stack[64];
        uint32_t top = 0u;
        stack[top++] = 0u;
        while (top > 0u) {
            const uint32_t ni = stack[--top];
            const auto& node = bvh->nodes[ni];
            const int cls = classifyAabbPlane(node.lo, node.hi, plane, eps);
            if (cls > 0) {
                copySubtree(ni, posOut);
                continue;
            }
            if (cls < 0) {
                copySubtree(ni, negOut);
                continue;
            }
            if (node.info[2] == spatial::FloatBoxHierarchy::kLeaf) {
                const uint32_t first = node.info[0];
                const uint32_t count = node.info[1];
                for (uint32_t k = 0; k < count; ++k) {
                    clipTriangleToHalves(input, bvh->order[first + k], plane, dists, sides,
                                         capPolicy.skinTransfer, posOut, negOut);
                }
            } else if (top + 2u <= 64u) {
                stack[top++] = node.info[2];
                stack[top++] = node.info[3];
            }
        }
    } else {
        for (std::size_t t = 0; t < triCount; ++t) {
            clipTriangleToHalves(input, t, plane, dists, sides,
                                 capPolicy.skinTransfer, posOut, negOut);
        }
    }
}

} // namespace slicer_detail

// Clips `input` into `outMesh` (positive half-space of `rawPlane`) reusing scratch buffers.
inline bool clipMeshToPositiveHalfSpaceOut(const SplitMesh& input,
                                           SplitMesh& outMesh,
                                           const CutPlane& rawPlane,
                                           const CapPolicy& capPolicy = {},
                                           const SplitBudgets& budgets = {},
                                           const spatial::FloatBoxHierarchy* prebuiltBvh = nullptr,
                                           slicer_detail::SlicerScratch* scratch = nullptr,
                                           bool skipInputValidation = false) {
    if (input.empty() || (!skipInputValidation && !input.valid()) || !rawPlane.isValid()) {
        return false;
    }
    const CutPlane plane = rawPlane.normalized();
    const float eps = std::max(budgets.epsilon, 1e-7f);

    if (prebuiltBvh && !prebuiltBvh->nodes.empty()) {
        const int boxCls = slicer_detail::classifyAabbPlane(
            prebuiltBvh->nodes[0].lo, prebuiltBvh->nodes[0].hi, plane, eps);
        if (boxCls > 0) {
            outMesh = input;
            return true;
        }
        if (boxCls < 0) {
            outMesh = SplitMesh{};
            return true;
        }
    }

    slicer_detail::SlicerScratch localScratch;
    auto& sc = scratch ? *scratch : localScratch;
    bool anyPos = false, anyNeg = false;
    slicer_detail::collectSideInternal(
        input, plane, prebuiltBvh, capPolicy, budgets, &sc.posBuilder, nullptr,
        anyPos, anyNeg, &sc.dists, &sc.sides);

    if (!anyPos) {
        outMesh = SplitMesh{};
        return true;
    }
    if (!anyNeg) {
        outMesh = input;
        return true;
    }
    if (capPolicy.generateCaps && !sc.posBuilder.mesh.empty()) {
        const Vec3f posCapNormal = detail::vScale(plane.normal, -1.f);
        (void)capOpenPlaneBoundary(sc.posBuilder.mesh, plane, posCapNormal, capPolicy,
                                   std::max(eps * 2.f, 2e-5f));
    }
    outMesh = std::move(sc.posBuilder.mesh);
    return true;
}

// Clips `mesh` in-place to the positive half-space of `plane` (dot(p - point, normal) >= 0)
// and caps the newly exposed planar cross-section. Optimized single-half path for Voronoi cells.
inline bool clipMeshToPositiveHalfSpace(SplitMesh& mesh,
                                        const CutPlane& rawPlane,
                                        const CapPolicy& capPolicy = {},
                                        const SplitBudgets& budgets = {},
                                        const spatial::FloatBoxHierarchy* prebuiltBvh = nullptr,
                                        slicer_detail::SlicerScratch* scratch = nullptr,
                                        bool skipInputValidation = false) {
    if (mesh.empty() || (!skipInputValidation && !mesh.valid()) || !rawPlane.isValid()) {
        return false;
    }
    const CutPlane plane = rawPlane.normalized();
    const float eps = std::max(budgets.epsilon, 1e-7f);

    slicer_detail::SlicerScratch localScratch;
    auto& sc = scratch ? *scratch : localScratch;
    bool anyPos = false, anyNeg = false;
    slicer_detail::collectSideInternal(
        mesh, plane, prebuiltBvh, capPolicy, budgets, &sc.posBuilder, nullptr,
        anyPos, anyNeg, &sc.dists, &sc.sides);

    if (!anyPos) {
        mesh = SplitMesh{};
        return true;
    }
    if (!anyNeg) {
        return true;
    }

    if (capPolicy.generateCaps && !sc.posBuilder.mesh.empty()) {
        const Vec3f posCapNormal = detail::vScale(plane.normal, -1.f);
        (void)capOpenPlaneBoundary(sc.posBuilder.mesh, plane, posCapNormal, capPolicy,
                                   std::max(eps * 2.f, 2e-5f));
    }
    std::swap(mesh, sc.posBuilder.mesh);
    return true;
}

// Slices `input` into positive (`dot >= 0`) and negative (`dot <= 0`) meshes along `rawPlane`,
// caps exposed cross-sections, and optionally splits disconnected islands.
inline PlaneSplitResult sliceMeshByPlane(const SplitMesh& input,
                                         const CutPlane& rawPlane,
                                         const CapPolicy& capPolicy = {},
                                         const SplitBudgets& budgets = {},
                                         const spatial::FloatBoxHierarchy* prebuiltBvh = nullptr) {
    PlaneSplitResult result{};
    if (input.empty() || !input.valid() || !rawPlane.isValid()) {
        return result;
    }

    const CutPlane plane = rawPlane.normalized();
    const float eps = std::max(budgets.epsilon, 1e-7f);

    const spatial::FloatBoxHierarchy* bvhPtr = prebuiltBvh;

    slicer_detail::HalfBuilder posBuilder;
    slicer_detail::HalfBuilder negBuilder;
    bool anyPos = false, anyNeg = false;
    slicer_detail::collectSideInternal(
        input, plane, bvhPtr, capPolicy, budgets, &posBuilder, &negBuilder, anyPos, anyNeg);

    if (!anyPos || !anyNeg) {
        result.didSplit = false;
        ShardOutput intact{};
        intact.shardId = 1u;
        intact.cellIndex = anyPos ? 0 : 1;
        intact.positiveSide = anyPos;
        intact.mesh = input;
        if (anyPos) {
            result.positiveShards.push_back(std::move(intact));
        } else {
            result.negativeShards.push_back(std::move(intact));
        }
        return result;
    }

    result.didSplit = true;
    const float capEps = std::max(eps * 2.f, 2e-5f);
    if (capPolicy.generateCaps) {
        if (!posBuilder.mesh.empty()) {
            const auto rep = capOpenPlaneBoundary(
                posBuilder.mesh, plane, detail::vScale(plane.normal, -1.f), capPolicy, capEps);
            result.capLoopCount += rep.loopCount;
        }
        if (!negBuilder.mesh.empty()) {
            const auto rep = capOpenPlaneBoundary(
                negBuilder.mesh, plane, plane.normal, capPolicy, capEps);
            result.capLoopCount += rep.loopCount;
        }
    }

    uint32_t nextShardId = 1u;
    auto finalizeSide = [&](SplitMesh& sideMesh, bool isPos, std::vector<ShardOutput>& dst) {
        if (sideMesh.empty()) return;
        std::vector<SplitMesh> parts;
        if (capPolicy.splitDisconnectedIslands) {
            parts = splitConnectedIslands(sideMesh, budgets.maxIslands, std::max(eps * 2.f, 1e-5f));
        } else {
            parts.push_back(std::move(sideMesh));
        }
        for (auto& part : parts) {
            ShardOutput shard{};
            shard.shardId = nextShardId++;
            shard.cellIndex = isPos ? 0 : 1;
            shard.positiveSide = isPos;
            shard.mesh = std::move(part);
            dst.push_back(std::move(shard));
        }
    };

    finalizeSide(posBuilder.mesh, true, result.positiveShards);
    finalizeSide(negBuilder.mesh, false, result.negativeShards);
    return result;
}

} // namespace aiverse::geometry::fracture
