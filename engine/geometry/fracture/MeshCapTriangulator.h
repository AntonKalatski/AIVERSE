#pragma once
// AIVERSE mesh-fracture: deterministic closed-loop assembly (supporting multiple
// disjoint contours and interior holes) and exact-predicate 2D cap triangulation.
// Reuses SPATIUM exact_predicates (engine/spatial/Tetrahedralization.h).
// Zero dependency on engine/render.

#include "MeshConnectivity.h"
#include "engine/spatial/Tetrahedralization.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

struct CapTriangulationReport {
    uint32_t loopCount = 0;
    uint32_t holeCount = 0;
    uint32_t trianglesAdded = 0;
};

namespace cap_detail {

struct Pt2 {
    double x = 0.0;
    double y = 0.0;
    SplitVertex sample{};
    detail::PosKey key{};
};

inline int orient2(const Pt2& a, const Pt2& b, const Pt2& c) noexcept {
    const double detL = (b.x - a.x) * (c.y - a.y);
    const double detR = (b.y - a.y) * (c.x - a.x);
    const double det = detL - detR;
    const double err = (std::fabs(detL) + std::fabs(detR)) * 3.3306690738754716e-16;
    if (det > err) return 1;
    if (det < -err) return -1;
    const std::array<double, 3> pa{a.x, a.y, 0.0};
    const std::array<double, 3> pb{b.x, b.y, 0.0};
    const std::array<double, 3> pc{c.x, c.y, 0.0};
    return spatial::exact_predicates::orient2dExact(pa, pb, pc, 0, 1);
}

inline double signedArea2(const std::vector<Pt2>& loop) noexcept {
    if (loop.size() < 3u) return 0.0;
    double sum = 0.0;
    const std::size_t n = loop.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto& a = loop[i];
        const auto& b = loop[(i + 1u) % n];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum;
}

inline bool pointInPolygonStrict(const Pt2& q, const std::vector<Pt2>& poly) noexcept {
    bool inside = false;
    const std::size_t n = poly.size();
    for (std::size_t i = 0, j = n - 1u; i < n; j = i++) {
        const auto& a = poly[j];
        const auto& b = poly[i];
        const bool straddle = ((a.y > q.y) != (b.y > q.y));
        if (straddle) {
            const double xCross = a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (q.x < xCross) {
                inside = !inside;
            }
        }
    }
    return inside;
}

inline bool pointNearSegment2(const Pt2& p, const Pt2& a, const Pt2& b, double tolSq) noexcept {
    const double abx = b.x - a.x;
    const double aby = b.y - a.y;
    const double len2 = abx * abx + aby * aby;
    if (len2 <= 1e-24) {
        const double dx = p.x - a.x;
        const double dy = p.y - a.y;
        return (dx * dx + dy * dy) <= tolSq;
    }
    const double t = std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / len2, 0.0, 1.0);
    const double qx = a.x + t * abx - p.x;
    const double qy = a.y + t * aby - p.y;
    return (qx * qx + qy * qy) <= tolSq;
}

inline bool pointInTriangleClosed(const Pt2& p, const Pt2& a, const Pt2& b, const Pt2& c) noexcept {
    const int o1 = orient2(a, b, p);
    const int o2 = orient2(b, c, p);
    const int o3 = orient2(c, a, p);
    return o1 >= 0 && o2 >= 0 && o3 >= 0;
}

inline bool sameCoord(const Pt2& a, const Pt2& b) noexcept {
    return a.key == b.key || (std::fabs(a.x - b.x) <= 1e-11 && std::fabs(a.y - b.y) <= 1e-11);
}

// Bridges a CW hole loop into a CCW outer loop using Eberly's mutually-visible vertex search
// without adding or removing any original boundary vertices (preserving exact edge parity).
inline std::vector<Pt2> bridgeHoleIntoOuter(const std::vector<Pt2>& outer,
                                            const std::vector<Pt2>& hole) {
    if (outer.size() < 3u || hole.size() < 3u) {
        return outer;
    }
    // 1. Find rightmost vertex M of the hole (ties: lowest y).
    std::size_t mIdx = 0u;
    for (std::size_t i = 1u; i < hole.size(); ++i) {
        if (hole[i].x > hole[mIdx].x ||
            (hole[i].x == hole[mIdx].x && hole[i].y < hole[mIdx].y)) {
            mIdx = i;
        }
    }
    const Pt2& M = hole[mIdx];

    // 2. Cast ray +X from M against edges of outer to find closest intersection I.
    double bestX = std::numeric_limits<double>::infinity();
    std::size_t bestEdge = 0u;
    bool foundEdge = false;
    const std::size_t on = outer.size();
    for (std::size_t i = 0u; i < on; ++i) {
        const auto& a = outer[i];
        const auto& b = outer[(i + 1u) % on];
        if ((a.y <= M.y && b.y > M.y) || (b.y <= M.y && a.y > M.y)) {
            const double dy = b.y - a.y;
            if (std::fabs(dy) <= 1e-15) continue;
            const double t = (M.y - a.y) / dy;
            const double ix = a.x + t * (b.x - a.x);
            if (ix >= M.x - 1e-12 && ix < bestX) {
                bestX = ix;
                bestEdge = i;
                foundEdge = true;
            }
        }
    }

    std::size_t bridgeOuterIdx = 0u;
    if (foundEdge) {
        const std::size_t e0 = bestEdge;
        const std::size_t e1 = (bestEdge + 1u) % on;
        std::size_t P = (outer[e0].x >= outer[e1].x) ? e0 : e1;
        Pt2 I{};
        I.x = bestX;
        I.y = M.y;

        // Check if any reflex vertex of outer lies inside triangle (M, I, P).
        const int triOri = orient2(M, I, outer[P]);
        if (triOri != 0) {
            double bestCos = -2.0;
            double bestDist2 = std::numeric_limits<double>::infinity();
            for (std::size_t i = 0u; i < on; ++i) {
                if (i == P || sameCoord(outer[i], outer[P]) || sameCoord(outer[i], M)) continue;
                const Pt2& prev = outer[(i + on - 1u) % on];
                const Pt2& next = outer[(i + 1u) % on];
                if (orient2(prev, outer[i], next) >= 0) continue; // only reflex vertices can block
                const bool inside = (triOri > 0)
                    ? pointInTriangleClosed(outer[i], M, I, outer[P])
                    : pointInTriangleClosed(outer[i], M, outer[P], I);
                if (!inside) continue;
                const double dx = outer[i].x - M.x;
                const double dy = outer[i].y - M.y;
                const double d2 = dx * dx + dy * dy;
                if (d2 <= 1e-24) continue;
                const double cosAng = dx / std::sqrt(d2);
                if (cosAng > bestCos + 1e-12 ||
                    (std::fabs(cosAng - bestCos) <= 1e-12 && d2 < bestDist2)) {
                    bestCos = cosAng;
                    bestDist2 = d2;
                    P = i;
                }
            }
        }
        bridgeOuterIdx = P;
    } else {
        // Fallback: closest vertex to M on outer contour.
        double bestD2 = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0u; i < on; ++i) {
            const double dx = outer[i].x - M.x;
            const double dy = outer[i].y - M.y;
            const double d2 = dx * dx + dy * dy;
            if (d2 < bestD2) {
                bestD2 = d2;
                bridgeOuterIdx = i;
            }
        }
    }

    // 3. Splice: outer[0..P], hole[mIdx..mIdx+hn-1], hole[mIdx], outer[P..on-1].
    std::vector<Pt2> merged;
    merged.reserve(outer.size() + hole.size() + 2u);
    for (std::size_t i = 0u; i <= bridgeOuterIdx; ++i) {
        merged.push_back(outer[i]);
    }
    const std::size_t hn = hole.size();
    for (std::size_t k = 0u; k <= hn; ++k) {
        merged.push_back(hole[(mIdx + k) % hn]);
    }
    for (std::size_t i = bridgeOuterIdx; i < on; ++i) {
        merged.push_back(outer[i]);
    }
    return merged;
}

// Deterministic exact-predicate ear clipping for a CCW simple polygon (allowing bridge
// duplicate coordinates and collinear boundary vertices without ever dropping boundary verts).
inline std::vector<std::array<std::size_t, 3>> earClipPolygon(const std::vector<Pt2>& poly) {
    std::vector<std::array<std::size_t, 3>> tris;
    if (poly.size() < 3u) return tris;

    std::vector<std::size_t> ring(poly.size());
    for (std::size_t i = 0u; i < poly.size(); ++i) ring[i] = i;
    tris.reserve(poly.size() - 2u);

    auto isEar = [&](std::size_t pos, bool allowCollinear) -> bool {
        const std::size_t m = ring.size();
        const std::size_t iPrev = ring[(pos + m - 1u) % m];
        const std::size_t iCurr = ring[pos];
        const std::size_t iNext = ring[(pos + 1u) % m];
        const Pt2& a = poly[iPrev];
        const Pt2& b = poly[iCurr];
        const Pt2& c = poly[iNext];
        const int o = orient2(a, b, c);
        if (allowCollinear) {
            if (o < 0) return false;
        } else {
            if (o <= 0) return false;
        }
        if (o > 0) {
            constexpr double kDiagTol = 1e-6;
            constexpr double kDiagTolSq = kDiagTol * kDiagTol;
            const double minX = std::min({a.x, b.x, c.x}) - kDiagTol;
            const double maxX = std::max({a.x, b.x, c.x}) + kDiagTol;
            const double minY = std::min({a.y, b.y, c.y}) - kDiagTol;
            const double maxY = std::max({a.y, b.y, c.y}) + kDiagTol;
            for (std::size_t k = 0u; k < m; ++k) {
                const std::size_t idx = ring[k];
                if (idx == iPrev || idx == iCurr || idx == iNext) continue;
                const Pt2& q = poly[idx];
                if (q.x < minX || q.x > maxX || q.y < minY || q.y > maxY) continue;
                if (sameCoord(q, a) || sameCoord(q, b) || sameCoord(q, c)) continue;
                if (pointInTriangleClosed(q, a, b, c) || pointNearSegment2(q, c, a, kDiagTolSq)) {
                    return false;
                }
            }
        }
        return true;
    };

    // Guard against pathological inputs. Rotating cursor gives O(m^2) balanced ear peeling.
    std::size_t guard = ring.size() * 4u + 16u;
    std::size_t cursor = 0u;
    while (ring.size() > 3u && guard-- > 0u) {
        bool clipped = false;
        const std::size_t m = ring.size();
        // Pass 1: peel the first strictly convex ear from rotating cursor (balanced O(m^2)).
        for (std::size_t step = 0u; step < m; ++step) {
            const std::size_t pos = (cursor + step) % m;
            if (!isEar(pos, false)) continue;
            tris.push_back({ring[(pos + m - 1u) % m], ring[pos], ring[(pos + 1u) % m]});
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pos));
            cursor = ring.empty() ? 0u : (pos % ring.size());
            clipped = true;
            break;
        }
        if (!clipped) {
            // Pass 2: peel a collinear ear (zero-area ear on a subdivided straight boundary).
            for (std::size_t pos = 0u; pos < m; ++pos) {
                if (!isEar(pos, true)) continue;
                const std::size_t ia = ring[(pos + m - 1u) % m];
                const std::size_t ib = ring[pos];
                const std::size_t ic = ring[(pos + 1u) % m];
                if (orient2(poly[ia], poly[ib], poly[ic]) > 0) {
                    tris.push_back({ia, ib, ic});
                }
                ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pos));
                cursor = ring.empty() ? 0u : (pos % ring.size());
                clipped = true;
                break;
            }
        }
        if (!clipped) {
            // Last resort for near-degenerate pinch: clip any positive-area triple.
            bool forced = false;
            for (std::size_t pos = 0u; pos < m; ++pos) {
                const std::size_t ia = ring[(pos + m - 1u) % m];
                const std::size_t ib = ring[pos];
                const std::size_t ic = ring[(pos + 1u) % m];
                if (orient2(poly[ia], poly[ib], poly[ic]) > 0) {
                    tris.push_back({ia, ib, ic});
                    ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pos));
                    cursor = ring.empty() ? 0u : (pos % ring.size());
                    forced = true;
                    break;
                }
            }
            if (!forced) break;
        }
    }
    if (ring.size() == 3u && orient2(poly[ring[0]], poly[ring[1]], poly[ring[2]]) > 0) {
        tris.push_back({ring[0], ring[1], ring[2]});
    }
    return tris;
}

inline SplitVertex makeCapVertex(const SplitVertex& src,
                                 const Vec3f& capNormal,
                                 const Vec3f& uAxis,
                                 const Vec3f& vAxis,
                                 const Vec3f& uvOrigin,
                                 float invSpanU,
                                 float invSpanV,
                                 const CapPolicy& policy) noexcept {
    SplitVertex v = src;
    v.normal = capNormal;
    v.tangent = {uAxis[0], uAxis[1], uAxis[2], 1.f};
    const Vec3f rel = detail::vSub(src.pos, uvOrigin);
    float u = detail::vDot(rel, uAxis);
    float w = detail::vDot(rel, vAxis);
    if (policy.uvMode == CapUvMode::NormalizedBounds) {
        u *= invSpanU;
        w *= invSpanV;
    }
    v.uv = {u * policy.uvScale + policy.uvOffset[0], w * policy.uvScale + policy.uvOffset[1]};
    v.color = policy.capVertexColor;
    if (policy.skinTransfer == SkinWeightTransfer::RigidUnweighted) {
        v.joints = {0, 0, 0, 0};
        v.weights = {0, 0, 0, 0};
    } else if (policy.skinTransfer == SkinWeightTransfer::NearestDominantJoint && src.hasSkinning()) {
        uint8_t bestJ = 0u, bestW = 0u;
        for (int i = 0; i < 4; ++i) {
            if (src.weights[size_t(i)] > bestW) {
                bestW = src.weights[size_t(i)];
                bestJ = src.joints[size_t(i)];
            }
        }
        v.joints = {bestJ, 0, 0, 0};
        v.weights = {bestW > 0u ? uint8_t(255u) : uint8_t(0u), 0, 0, 0};
    }
    v.flags = static_cast<uint8_t>(kSplitVertexCap | kSplitVertexSeam);
    return v;
}

} // namespace cap_detail

// Extracts every unmatched directed boundary edge on `plane` from `mesh`, stitches them into
// closed 2D contours/holes, triangulates them, and appends cap triangles directly into `mesh`.
// `capOutwardNormal` must be `+plane.normal` for the negative half and `-plane.normal` for the
// positive half. Automatically handles coplanar faces, concave L-shapes, and hollow holes.
inline CapTriangulationReport capOpenPlaneBoundary(SplitMesh& mesh,
                                                   const CutPlane& plane,
                                                   const Vec3f& capOutwardNormal,
                                                   const CapPolicy& policy,
                                                   float planeEps = 1e-4f) {
    CapTriangulationReport report{};
    if (!policy.generateCaps || mesh.empty()) {
        return report;
    }

    const double invQ = 100000.0;
    const float planeTol = std::max(planeEps, 2e-5f);
    const std::size_t triCount = mesh.triangleCount();

    // 1. Identify ONLY vertices lying on the cut plane and weld them via a flat sorted array.
    std::vector<std::pair<detail::PosKey, uint32_t>> planeVerts;
    planeVerts.reserve(64u);
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        if (std::fabs(plane.signedDistance(mesh.vertices[i].pos)) <= planeTol) {
            planeVerts.emplace_back(detail::makePosKey(mesh.vertices[i].pos, invQ), static_cast<uint32_t>(i));
        }
    }
    if (planeVerts.size() < 3u) {
        return report;
    }
    std::sort(planeVerts.begin(), planeVerts.end());

    std::vector<uint32_t> vertToPlaneId(mesh.vertices.size(), UINT32_MAX);
    std::vector<uint32_t> planeIdToSampleVert;
    std::vector<detail::PosKey> planeIdToKey;
    planeIdToSampleVert.reserve(planeVerts.size());
    planeIdToKey.reserve(planeVerts.size());

    for (std::size_t i = 0u; i < planeVerts.size(); ++i) {
        if (i == 0u || planeVerts[i].first != planeVerts[i - 1u].first) {
            planeIdToKey.push_back(planeVerts[i].first);
            planeIdToSampleVert.push_back(planeVerts[i].second);
        }
        vertToPlaneId[planeVerts[i].second] = static_cast<uint32_t>(planeIdToSampleVert.size() - 1u);
    }
    const std::size_t numPlaneIds = planeIdToSampleVert.size();
    if (numPlaneIds < 3u) {
        return report;
    }

    // 2. Collect directed edges whose BOTH endpoints lie on the cut plane into a flat vector.
    struct RawEdge {
        uint32_t lo;
        uint32_t hi;
        int8_t dir; // +1 for (lo->hi), -1 for (hi->lo)
    };
    std::vector<RawEdge> rawEdges;
    rawEdges.reserve(numPlaneIds * 4u);
    for (std::size_t t = 0; t < triCount; ++t) {
        const uint32_t v[3] = {
            mesh.indices[3u * t + 0u],
            mesh.indices[3u * t + 1u],
            mesh.indices[3u * t + 2u]
        };
        const uint32_t p[3] = {vertToPlaneId[v[0]], vertToPlaneId[v[1]], vertToPlaneId[v[2]]};
        for (int e = 0; e < 3; ++e) {
            const uint32_t a = p[e];
            const uint32_t b = p[(e + 1) % 3];
            if (a == UINT32_MAX || b == UINT32_MAX || a == b) continue;
            if (a < b) {
                rawEdges.push_back({a, b, +1});
            } else {
                rawEdges.push_back({b, a, -1});
            }
        }
    }
    if (rawEdges.size() < 3u) {
        return report;
    }
    std::sort(rawEdges.begin(), rawEdges.end(), [](const RawEdge& lhs, const RawEdge& rhs) {
        if (lhs.lo != rhs.lo) return lhs.lo < rhs.lo;
        return lhs.hi < rhs.hi;
    });

    // Reduce net balance per undirected pair; unmatched mesh edges become reversed cap edges.
    struct DirectedEdge {
        uint32_t from;
        uint32_t to;
        bool used = false;
    };
    std::vector<DirectedEdge> capEdges;
    capEdges.reserve(numPlaneIds * 2u);
    for (std::size_t i = 0u; i < rawEdges.size();) {
        const uint32_t lo = rawEdges[i].lo;
        const uint32_t hi = rawEdges[i].hi;
        int32_t net = 0;
        while (i < rawEdges.size() && rawEdges[i].lo == lo && rawEdges[i].hi == hi) {
            net += rawEdges[i].dir;
            ++i;
        }
        if (net > 0) {
            for (int32_t c = 0; c < net; ++c) capEdges.push_back({hi, lo, false});
        } else if (net < 0) {
            for (int32_t c = 0; c < -net; ++c) capEdges.push_back({lo, hi, false});
        }
    }
    if (capEdges.size() < 3u) {
        return report;
    }

    // 3. Project plane points onto right-handed 2D basis (uAxis, vAxis) once.
    Vec3f uAxis{}, vAxis{};
    detail::buildOrthonormalBasis(capOutwardNormal, uAxis, vAxis);

    std::vector<cap_detail::Pt2> planePts(numPlaneIds);
    for (std::size_t id = 0u; id < numPlaneIds; ++id) {
        const SplitVertex& sv = mesh.vertices[planeIdToSampleVert[id]];
        const double rx = double(sv.pos[0]) - double(plane.point[0]);
        const double ry = double(sv.pos[1]) - double(plane.point[1]);
        const double rz = double(sv.pos[2]) - double(plane.point[2]);
        planePts[id].x = rx * double(uAxis[0]) + ry * double(uAxis[1]) + rz * double(uAxis[2]);
        planePts[id].y = rx * double(vAxis[0]) + ry * double(vAxis[1]) + rz * double(vAxis[2]);
        planePts[id].sample = sv;
        planePts[id].key = planeIdToKey[id];
    }

    // Build flat CSR outgoing adjacency indexed directly by planeId (zero nested heap allocations).
    std::vector<uint32_t> outHead(numPlaneIds + 1u, 0u);
    for (std::size_t i = 0; i < capEdges.size(); ++i) {
        ++outHead[capEdges[i].from + 1u];
    }
    for (std::size_t id = 0u; id < numPlaneIds; ++id) {
        outHead[id + 1u] += outHead[id];
    }
    std::vector<uint32_t> outCursor(outHead.begin(), outHead.end());
    std::vector<std::size_t> outEdges(capEdges.size(), 0u);
    for (std::size_t i = 0; i < capEdges.size(); ++i) {
        outEdges[outCursor[capEdges[i].from]++] = i;
    }

    // 4. Trace closed loops deterministically (selecting sharpest right turn on pinch vertices).
    std::vector<std::vector<cap_detail::Pt2>> loops;
    for (std::size_t startIdx = 0; startIdx < capEdges.size(); ++startIdx) {
        if (capEdges[startIdx].used) continue;
        std::vector<cap_detail::Pt2> loop;
        std::size_t curEdge = startIdx;
        const uint32_t startId = capEdges[startIdx].from;
        std::size_t guard = capEdges.size() + 2u;
        bool closed = false;

        while (guard-- > 0u) {
            capEdges[curEdge].used = true;
            const uint32_t fromId = capEdges[curEdge].from;
            const uint32_t nextId = capEdges[curEdge].to;
            loop.push_back(planePts[fromId]);
            if (nextId == startId) {
                closed = true;
                break;
            }
            const uint32_t ob = outHead[nextId];
            const uint32_t oe = outHead[nextId + 1u];
            if (ob == oe) break;

            std::size_t chosen = capEdges.size();
            if (oe - ob == 1u) {
                if (!capEdges[outEdges[ob]].used) chosen = outEdges[ob];
            } else {
                const cap_detail::Pt2& prevPt = planePts[fromId];
                const cap_detail::Pt2& curPt = planePts[nextId];
                const double inAng = std::atan2(curPt.y - prevPt.y, curPt.x - prevPt.x);
                double bestTurn = 1e30;
                for (uint32_t k = ob; k < oe; ++k) {
                    const std::size_t cand = outEdges[k];
                    if (capEdges[cand].used) continue;
                    const cap_detail::Pt2& toPt = planePts[capEdges[cand].to];
                    const double outAng = std::atan2(toPt.y - curPt.y, toPt.x - curPt.x);
                    double turn = outAng - inAng;
                    while (turn <= -3.14159265358979323846) turn += 6.28318530717958647692;
                    while (turn > 3.14159265358979323846) turn -= 6.28318530717958647692;
                    if (turn < bestTurn) {
                        bestTurn = turn;
                        chosen = cand;
                    }
                }
            }
            if (chosen == capEdges.size()) break;
            curEdge = chosen;
        }
        if (closed && loop.size() >= 3u) {
            loops.push_back(std::move(loop));
        }
    }
    if (loops.empty()) {
        return report;
    }

    // 5. Partition into outer contours (signedArea > 0) and interior holes (signedArea < 0).
    struct Contour {
        std::vector<cap_detail::Pt2> pts;
        double area2 = 0.0;
        std::vector<std::size_t> holes;
    };
    std::vector<Contour> outers;
    std::vector<std::vector<cap_detail::Pt2>> holes;

    for (auto& lp : loops) {
        const double a2 = cap_detail::signedArea2(lp);
        if (a2 > 1e-14) {
            outers.push_back({std::move(lp), a2, {}});
        } else if (a2 < -1e-14) {
            holes.push_back(std::move(lp));
        }
    }
    report.loopCount = static_cast<uint32_t>(outers.size() + holes.size());
    report.holeCount = static_cast<uint32_t>(holes.size());
    if (outers.empty()) {
        return report;
    }

    // Assign each hole to the smallest-area outer contour containing its first point.
    for (std::size_t h = 0u; h < holes.size(); ++h) {
        std::size_t bestOuter = outers.size();
        double bestArea = std::numeric_limits<double>::infinity();
        for (std::size_t o = 0u; o < outers.size(); ++o) {
            if (outers[o].area2 < bestArea &&
                cap_detail::pointInPolygonStrict(holes[h][0], outers[o].pts)) {
                bestArea = outers[o].area2;
                bestOuter = o;
            }
        }
        if (bestOuter < outers.size()) {
            outers[bestOuter].holes.push_back(h);
        }
    }

    // Compute UV origin and optional bounds normalization across all cap vertices.
    double minU = std::numeric_limits<double>::infinity();
    double maxU = -std::numeric_limits<double>::infinity();
    double minV = std::numeric_limits<double>::infinity();
    double maxV = -std::numeric_limits<double>::infinity();
    for (const auto& c : outers) {
        for (const auto& p : c.pts) {
            minU = std::min(minU, p.x);
            maxU = std::max(maxU, p.x);
            minV = std::min(minV, p.y);
            maxV = std::max(maxV, p.y);
        }
    }
    const Vec3f uvOrigin = (policy.uvMode == CapUvMode::PlanarWorld)
        ? Vec3f{0.f, 0.f, 0.f}
        : (policy.uvMode == CapUvMode::NormalizedBounds
               ? detail::vAdd(plane.point,
                              detail::vAdd(detail::vScale(uAxis, float(minU)),
                                           detail::vScale(vAxis, float(minV))))
               : plane.point);
    const float invSpanU = (maxU > minU + 1e-6) ? float(1.0 / (maxU - minU)) : 1.f;
    const float invSpanV = (maxV > minV + 1e-6) ? float(1.0 / (maxV - minV)) : 1.f;

    // Ensure triMaterialSlots and triIsCap match existing mesh triangles before appending caps.
    if (mesh.triMaterialSlots.size() < triCount) {
        mesh.triMaterialSlots.resize(triCount, 0u);
    }
    if (mesh.triIsCap.size() < triCount) {
        mesh.triIsCap.resize(triCount, 0u);
    }

    // 6. Bridge holes (ordered rightmost max-X descending) and triangulate each contour.
    for (auto& contour : outers) {
        // Fast O(m) star-shaped / convex centroid-fan path: mathematically exact whenever
        // every boundary edge is strictly CCW around centroid with total winding == +2*pi.
        // Handles arbitrary collinear subdivided edges with zero slivers and exact edge parity.
        if (contour.holes.empty() && contour.pts.size() >= 3u) {
            const std::size_t m = contour.pts.size();
            double cx = 0.0, cy = 0.0;
            Vec3f cPos{0.f, 0.f, 0.f};
            for (std::size_t i = 0u; i < m; ++i) {
                cx += contour.pts[i].x;
                cy += contour.pts[i].y;
                cPos = detail::vAdd(cPos, contour.pts[i].sample.pos);
            }
            cap_detail::Pt2 centerPt{};
            centerPt.x = cx / double(m);
            centerPt.y = cy / double(m);
            bool starValid = true;
            double totalAngle = 0.0;
            for (std::size_t i = 0u; i < m; ++i) {
                const auto& a = contour.pts[i];
                const auto& b = contour.pts[(i + 1u) % m];
                if (cap_detail::orient2(centerPt, a, b) <= 0) {
                    starValid = false;
                    break;
                }
                const double ax = a.x - centerPt.x, ay = a.y - centerPt.y;
                const double bx = b.x - centerPt.x, by = b.y - centerPt.y;
                const double cross = ax * by - ay * bx;
                const double dot = ax * bx + ay * by;
                totalAngle += std::atan2(cross, dot);
            }
            if (starValid && std::fabs(totalAngle - 6.28318530717958647692) < 1e-2) {
                SplitVertex centerSample = contour.pts[0].sample;
                centerSample.pos = detail::vScale(cPos, 1.f / float(m));
                const uint32_t centerIdx = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(cap_detail::makeCapVertex(
                    centerSample, capOutwardNormal, uAxis, vAxis,
                    uvOrigin, invSpanU, invSpanV, policy));
                const uint32_t baseRing = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.reserve(mesh.vertices.size() + m);
                for (std::size_t i = 0u; i < m; ++i) {
                    mesh.vertices.push_back(cap_detail::makeCapVertex(
                        contour.pts[i].sample, capOutwardNormal, uAxis, vAxis,
                        uvOrigin, invSpanU, invSpanV, policy));
                }
                for (std::size_t i = 0u; i < m; ++i) {
                    mesh.indices.push_back(centerIdx);
                    mesh.indices.push_back(baseRing + static_cast<uint32_t>(i));
                    mesh.indices.push_back(baseRing + static_cast<uint32_t>((i + 1u) % m));
                    mesh.triMaterialSlots.push_back(policy.capMaterialSlot);
                    mesh.triIsCap.push_back(1u);
                    ++report.trianglesAdded;
                }
                continue;
            }
        }

        std::sort(contour.holes.begin(), contour.holes.end(), [&](std::size_t ha, std::size_t hb) {
            auto maxX = [](const std::vector<cap_detail::Pt2>& h) {
                double mx = -std::numeric_limits<double>::infinity();
                for (const auto& p : h) mx = std::max(mx, p.x);
                return mx;
            };
            const double xa = maxX(holes[ha]);
            const double xb = maxX(holes[hb]);
            if (xa != xb) return xa > xb;
            return ha < hb;
        });

        std::vector<cap_detail::Pt2> poly = contour.pts;
        for (std::size_t hIdx : contour.holes) {
            poly = cap_detail::bridgeHoleIntoOuter(poly, holes[hIdx]);
        }

        const auto tris = cap_detail::earClipPolygon(poly);
        if (tris.empty()) continue;

        // Deduplicate cap vertices by PosKey within this contour so bridge vertices share indices.
        std::map<detail::PosKey, uint32_t> capVertMap;
        std::vector<uint32_t> polyToVert(poly.size(), 0u);
        for (std::size_t i = 0u; i < poly.size(); ++i) {
            const auto it = capVertMap.find(poly[i].key);
            if (it != capVertMap.end()) {
                polyToVert[i] = it->second;
            } else {
                const uint32_t newIdx = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(cap_detail::makeCapVertex(
                    poly[i].sample, capOutwardNormal, uAxis, vAxis,
                    uvOrigin, invSpanU, invSpanV, policy));
                capVertMap.emplace(poly[i].key, newIdx);
                polyToVert[i] = newIdx;
            }
        }

        for (const auto& tri : tris) {
            const uint32_t i0 = polyToVert[tri[0]];
            const uint32_t i1 = polyToVert[tri[1]];
            const uint32_t i2 = polyToVert[tri[2]];
            if (i0 == i1 || i1 == i2 || i2 == i0) continue;
            mesh.indices.push_back(i0);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i2);
            mesh.triMaterialSlots.push_back(policy.capMaterialSlot);
            mesh.triIsCap.push_back(1u);
            ++report.trianglesAdded;
        }
    }
    return report;
}

} // namespace aiverse::geometry::fracture
