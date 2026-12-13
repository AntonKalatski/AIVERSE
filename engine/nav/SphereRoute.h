// Smooth planet routes (NAV planet polish, 4.1.0): turns of bounded curvature between the great-circle legs of a
// SphereNavigation route, cell-verified, and route following on the sphere. Trig-free Fixed / integer maths with
// fixed orders, so every result is identical on every platform; GpuSphereRoute.h runs the route sampling and the
// clearance walks on the GPU bit for bit.
//
// Geometry
//  - The input is a SphereRoute (SphereNavigation::smoothPath / routeFromKept): vertices V_0..V_m (cell centres),
//    leg k = the great-circle arc V_{k-1} -> V_k, viaLink[k] = leg k is an off-mesh link hop (not walked).
//  - Corner k (0 < k < m) is every interior vertex whose two legs are both surface legs; a vertex next to a link
//    stays a sharp corner (a route is never smoothed across a link).
//  - Fillet at corner V with radius r: in the gnomonic plane at V (the tangent plane X . V = 1, where great circles
//    through V are straight lines) the legs leave V along the unit tangents u1 (toward V_{k-1}) and u2 (toward
//    V_{k+1}); cos 2a = u1 . u2 (2a: interior angle). The circle of radius r tangent to both lines touches them at
//    distance d = r cos a / sin a from V. It is the rational quadratic Bezier with control points V + d u1, V,
//    V + d u2 and middle weight w = sin a (cos of half the turn); its sphere image is normalize(X(t)) because the
//    weight denominator only scales X. Sphere tangency at both ends is exact (gnomonic maps preserve incidence and
//    tangency), and the geodesic curvature equals 1 / r up to the gnomonic distortion near V (relative error of
//    order d^2 + r^2 in radians; measured in tests/libraries/nav_sphere_route.cpp). Radii are in unit-sphere units
//    (radians for small values: divide metres by the planet radius).
//  - Clamping: d <= 15/32 of the leg chord when the leg's other end is a corner too (fillets never overlap), else
//    31/32 of it; the achieved radius is then r' = d sin a / cos a <= r. Corners with cos a < 1/128 (straight
//    enough) or sin a < 1/128 (a U-turn), or with d below a quarter of the smallest cell step, stay sharp.
//  - Clearance: the route is cut into chains, one per corner, from the boundary on its incoming leg to the boundary
//    on its outgoing leg (a leg midpoint between two corners, else the leg's far vertex; legs between two
//    non-corners form plain chains). Each corner tries r, r/2, ... (`tries` radii, duplicates after clamping
//    skipped) and finally the sharp corner; the first candidate whose chain walk is clear wins. A chain walk samples
//    every piece at n = floor(chord * kSphereLineSamplesPerStep / minStepChord) + 1 evenly spaced parameters (the
//    density of lineWalk), maps each unnormalised point with the topology's cellFromDir and enters every new cell
//    by a legal surface step (SphereNavigation::surfaceStep); clear when it ends on the chain's end cell (the
//    midpoint's cell, or the vertex). The chosen walks concatenate into SphereSmoothRoute::cells, a legal cell walk
//    (link hops append their landing cell). A chain whose sharp candidate fails too (its sampling disagrees with
//    lineWalk's) is kept sharp and counted in `unverified` (zero on every tested map).
//  - Pieces: legs are split into pieces of chord <= maxPieceChord (default 1/8, keeps the normalised linear
//    interpolation within 0.2 % of constant speed), fillets into kSphereFilletPieces parameter pieces. Piece length
//    = the exact chord between its normalised end points (integer isqrt of raw differences), so route length is a
//    sum of chords: never shorter than the straight chord start -> goal (the triangle inequality), and fillets
//    never longer than the corner they replace in the gnomonic plane (r (pi - 2a) <= 2 d).
//  - Distance s -> pose: the last piece with start <= s (binary search), f = (s - start) / length, t = t0 + (t1 -
//    t0) f; dir = normalize(X(t)); heading = normalize(normal x dir) on legs (normal: unit normal of the original
//    leg's great circle, exact cross product rounded once), on fillets the tangent projection of the curve
//    derivative normalize(D - dir (dir . D)), D = 256 ((w V - P0)(1 - t) + (P2 - w V) t) (scaled before rounding).
// Following (followSphereRoute): Steering.h conventions on the sphere. Nearest route point inside a progress window
// (integer projection of the agent onto each piece's chord, then the pose at that distance; least squared distance,
// first on ties), progress = its distance, offset = the chord to it; replan when offset > corridor. Lookahead target
// at progress + lookahead, clamped to the route end and to the next link takeoff; desired heading = unit tangent at
// the agent toward the target; speed = SteerParams::maxSpeed, slowed inside slowRadius of the end (steerDesired's
// rule). The follower is CPU control code (per agent, no bulk work): GPU-TWIN: exempt — per-agent control logic.
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"
#include "engine/nav/SphereNavigation.h"
#include "engine/nav/Steering.h"
#include "engine/spatial/CubeSphere.h"

namespace aiverse::nav {

inline constexpr uint32_t kSphereRouteLeg = 0, kSphereRouteFillet = 1, kSphereRouteLink = 2;
inline constexpr uint32_t kSphereFilletPieces = 8;

struct SphereRoutePiece {
    uint32_t kind = kSphereRouteLeg;
    int32_t corner = -1;            // fillet: the route vertex it rounds
    Vec3 p0, p1, p2;                // leg / link: X = p0 (1 - t) + p2 t; fillet: X = (1-t)^2 p0 + 2 t (1-t) w p1 + t^2 p2
    Vec3 normal;                    // leg / link: unit normal of the leg's great circle (fillet: zero)
    Fixed w, t0, t1;                // fillet weight, parameter range of the piece
    Fixed start, length;            // distance along the route at the piece start, chord of the piece
};
struct SphereCorner {
    int vertex = -1;
    Fixed requested, radius, tangent;   // radius 0: sharp; tangent: d in the gnomonic plane
    uint32_t candidates = 0, tried = 0; // radii offered / walked until the choice
    bool sharp = true, blocked = false; // blocked: a larger radius failed its clearance walk
};
struct SphereSmoothParams {
    Fixed radius;                                   // requested turn radius (unit-sphere units); 0: sharp corners
    uint32_t tries = 4;                             // radii r, r/2, ..., r/2^(tries-1), then the sharp corner
    Fixed maxPieceChord = Fixed::fromRatio(1, 8);
};
struct SphereSmoothRoute {
    std::vector<SphereRoutePiece> pieces;
    std::vector<SphereCorner> corners;
    std::vector<int> cells;         // legal cell walk of the whole route (link hops append the landing cell)
    Vec3 startDir, endDir;
    Fixed length, cell;             // total length; smallest cell step chord (follower defaults)
    uint32_t unverified = 0;        // plain legs whose walk failed: cells from lineWalk / the path step instead
    std::vector<int> failedCorners; // corner chains with no clear candidate (smoothRouteTurns demotes them and re-plans)
    uint32_t replans = 0;           // demotion rounds smoothRouteTurns needed
};
// The candidate chains of one route (planSmoothRoute): walk them (walkSmoothCandidates or the GPU twin), then
// assembleSmoothRoute picks the first clear candidate per chain.
struct SphereRouteCandidate {
    uint32_t first = 0, count = 0;  // pieces[first .. first + count)
    int startCell = -1, endCell = -1;
    Fixed radius, tangent;
    bool sharp = true;
};
struct SphereRouteChain {
    uint32_t kind = 0;              // 0 corner, 1 plain leg, 2 link hop
    int vertex = -1;                // corner vertex; link: landing vertex
    uint32_t first = 0, count = 0;  // candidates (link: pieces) in try order, the last one sharp
};
struct SphereRoutePlan {
    std::vector<SphereRoutePiece> pieces;
    std::vector<SphereRouteCandidate> candidates;
    std::vector<SphereRouteChain> chains;
    Fixed requested;
    int startCell = -1, endCell = -1;
    std::vector<uint8_t> demoted;   // per vertex: kept sharp and split there (chains end / start on its cell)
};

// ---- piece maths (the GPU kernels run the same operations in the same order) ----
// Exact chord between two Fixed points (integer isqrt of the raw differences, so short chords keep full precision).
inline Fixed sphereRouteChord(const Vec3& a, const Vec3& b) {
    const int64_t dx = int64_t(a.x.bits()) - int64_t(b.x.bits()), dy = int64_t(a.y.bits()) - int64_t(b.y.bits()),
                  dz = int64_t(a.z.bits()) - int64_t(b.z.bits());
    return sphereQ16(sphereNavIsqrt(uint64_t(dx * dx + dy * dy + dz * dz)));
}
// Unit normal of the great circle a -> b: the exact raw cross product rounded once, normalised.
inline Vec3 sphereRouteNormal(const Vec3& a, const Vec3& b) {
    auto r = [](Fixed v) { return int64_t(v.bits()); };
    auto c = [](int64_t p, int64_t q) { return Fixed::fromRatio(p - q, 65536); };
    return fxNormalize(Vec3{c(r(a.y) * r(b.z), r(a.z) * r(b.y)), c(r(a.z) * r(b.x), r(a.x) * r(b.z)), c(r(a.x) * r(b.y), r(a.y) * r(b.x))});
}
// Unnormalised point of a piece at parameter t (cellFromDir accepts it as is).
inline Vec3 sphereRoutePoint(const SphereRoutePiece& p, Fixed t) {
    const Fixed omt = Fixed::fromInt(1) - t;
    if (p.kind != kSphereRouteFillet) return p.p0 * omt + p.p2 * t;
    const Fixed b0 = omt * omt, b1 = t * omt * p.w, b2 = t * t;
    return p.p0 * b0 + p.p1 * (b1 + b1) + p.p2 * b2;
}
inline SpherePose sphereRoutePose(const SphereRoutePiece& p, Fixed t) {
    SpherePose s;
    s.dir = fxNormalize(sphereRoutePoint(p, t));
    if (p.kind != kSphereRouteFillet) {
        s.heading = fxNormalize(fxCross(p.normal, s.dir));
    } else {   // curve derivative D (scaled by 256 before rounding: D is small on small fillets), projected
        const Fixed omt = Fixed::fromInt(1) - t, k = Fixed::fromInt(256);
        const Vec3 wp1 = p.p1 * (p.w * k);
        const Vec3 d = (wp1 - p.p0 * k) * omt + (p.p2 * k - wp1) * t;
        s.heading = fxNormalize(d - s.dir * s.dir.dot(d));
    }
    return s;
}
// Index of the last piece with start <= s (pieces non-empty, starts strictly increasing).
inline size_t sphereRoutePieceAt(const std::vector<SphereRoutePiece>& pieces, Fixed s) {
    size_t lo = 0, hi = pieces.size() - 1;
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        if (pieces[mid].start <= s) lo = mid; else hi = mid - 1;
    }
    return lo;
}
// Pose at distance s along the route (clamped to [0, length]); segment = piece index, end = s reached the length.
inline SpherePose sampleSmoothRoute(const SphereSmoothRoute& r, Fixed s) {
    if (r.pieces.empty()) { SpherePose p; p.dir = r.startDir; p.end = true; return p; }
    if (s < Fixed{}) s = Fixed{};
    if (r.length < s) s = r.length;
    const size_t k = sphereRoutePieceAt(r.pieces, s);
    const SphereRoutePiece& p = r.pieces[k];
    Fixed f = p.length == Fixed{} ? Fixed{} : (s - p.start) / p.length;
    if (Fixed::fromInt(1) < f) f = Fixed::fromInt(1);
    SpherePose pose = sphereRoutePose(p, p.t0 + (p.t1 - p.t0) * f);
    pose.segment = k;
    pose.end = !(s < r.length);
    return pose;
}
// Walk of consecutive pieces from startCell: samples i = 1..n of every piece (link pieces skipped), each new cell
// entered by a legal surface step; clear when the walk ends on endCell. Same fields as SphereLine (samples: total).
inline SphereLine sphereRouteWalk(SphereNavigation& nav, const SphereRoutePiece* pieces, size_t count, int startCell, int endCell,
                                  std::vector<int>* cells = nullptr) {
    SphereLine r;
    r.stop = startCell;
    if (cells) cells->push_back(startCell);
    const uint32_t minStep = nav.minStepChord();
    int cur = startCell;
    for (size_t k = 0; k < count; ++k) {
        const SphereRoutePiece& p = pieces[k];
        if (p.kind == kSphereRouteLink) continue;
        const uint32_t n = uint32_t(p.length.bits()) * kSphereLineSamplesPerStep / minStep + 1;
        const Fixed dt = p.t1 - p.t0;
        for (uint32_t i = 1; i <= n; ++i) {
            const Fixed t = p.t0 + dt * Fixed::fromInt(i) / Fixed::fromInt(n);
            const int c = nav.topology().cellFromDir(sphereRoutePoint(p, t));
            ++r.samples;
            if (c == cur) continue;
            const uint32_t step = nav.surfaceStep(cur, c);
            if (step == kSphereNavNone) { r.stop = cur; return r; }
            r.cost += step; ++r.entered; cur = c;
            if (cells) cells->push_back(c);
        }
    }
    r.stop = cur;
    r.clear = cur == endCell;
    return r;
}

namespace sphere_route_detail {
// Leg pieces P -> Q (unit points on the great circle with unit normal n), chord-limited.
inline void legPieces(std::vector<SphereRoutePiece>& out, const Vec3& P, const Vec3& Q, const Vec3& n, Fixed maxChord, uint32_t kind = kSphereRouteLeg) {
    const Fixed chord = sphereRouteChord(P, Q);
    if (chord == Fixed{}) return;
    int64_t m = 1;
    if (kind == kSphereRouteLeg && maxChord > Fixed{}) {
        m = int64_t((chord.bits() + maxChord.bits() - 1) / maxChord.bits());
        m = std::clamp<int64_t>(m, 1, 64);
    }
    SphereRoutePiece base;
    base.kind = kind; base.p0 = P; base.p2 = Q; base.normal = n;
    Vec3 prev = P;
    for (int64_t j = 0; j < m; ++j) {
        SphereRoutePiece pc = base;
        pc.t0 = Fixed::fromRatio(j, m); pc.t1 = Fixed::fromRatio(j + 1, m);
        const Vec3 e = j + 1 == m ? Q : fxNormalize(sphereRoutePoint(pc, pc.t1));
        pc.length = sphereRouteChord(prev, e);
        prev = e;
        if (pc.length > Fixed{}) out.push_back(pc);
    }
}
inline void filletPieces(std::vector<SphereRoutePiece>& out, int vertex, const Vec3& g1, const Vec3& V, const Vec3& g2, Fixed w) {
    SphereRoutePiece base;
    base.kind = kSphereRouteFillet; base.corner = vertex; base.p0 = g1; base.p1 = V; base.p2 = g2; base.w = w;
    Vec3 prev = fxNormalize(g1);
    for (uint32_t j = 0; j < kSphereFilletPieces; ++j) {
        SphereRoutePiece pc = base;
        pc.t0 = Fixed::fromRatio(j, kSphereFilletPieces); pc.t1 = Fixed::fromRatio(j + 1, kSphereFilletPieces);
        const Vec3 e = fxNormalize(sphereRoutePoint(pc, pc.t1));
        pc.length = sphereRouteChord(prev, e);
        prev = e;
        if (pc.length > Fixed{}) out.push_back(pc);
    }
}
} // namespace sphere_route_detail

// Candidate chains for every corner (radius ladder + sharp), plain legs and link hops, in route order.
inline SphereRoutePlan planSmoothRoute(SphereNavigation& nav, const SphereRoute& route, const SphereSmoothParams& prm,
                                       const std::vector<uint8_t>& demoted = {}) {
    using namespace sphere_route_detail;
    SphereRoutePlan plan;
    plan.requested = prm.radius;
    const size_t nv = route.vertices.size();
    plan.demoted = demoted;
    plan.demoted.resize(nv, 0);
    if (nv == 0) return plan;
    plan.startCell = route.vertices.front(); plan.endCell = route.vertices.back();
    const int m = int(nv) - 1;
    auto V = [&](int k) { return nav.cellDir(route.vertices[size_t(k)]); };
    auto link = [&](int k) { return size_t(k) < route.viaLink.size() && route.viaLink[size_t(k)] != 0; };   // leg k is a link
    auto corner = [&](int k) { return k > 0 && k < m && !link(k) && !link(k + 1) && !plan.demoted[size_t(k)]; };
    std::vector<Vec3> normal(nv), mid(nv);
    for (int k = 1; k <= m; ++k) {
        normal[size_t(k)] = sphereRouteNormal(V(k - 1), V(k));
        mid[size_t(k)] = fxNormalize(V(k - 1) + V(k));
    }
    const Fixed one = Fixed::fromInt(1), tiny = Fixed::fromRatio(1, 128), minD = sphereQ16(nav.minStepChord()) / 4;
    // boundary of leg k on the side of corner `at` (k or k - 1): midpoint when both ends are corners, else the far vertex
    auto boundary = [&](int k, int at, Vec3& p, int& cell) {
        const int far = at == k ? k - 1 : k;
        if (corner(k - 1) && corner(k)) { p = mid[size_t(k)]; cell = nav.topology().cellFromDir(p); }
        else { p = V(far); cell = route.vertices[size_t(far)]; }
    };
    for (int k = 1; k <= m; ++k) {
        if (link(k)) {   // link hop: one piece, not walked
            SphereRouteChain ch; ch.kind = 2; ch.vertex = k; ch.first = uint32_t(plan.pieces.size());
            legPieces(plan.pieces, V(k - 1), V(k), normal[size_t(k)], Fixed{}, kSphereRouteLink);
            ch.count = uint32_t(plan.pieces.size()) - ch.first;
            plan.chains.push_back(ch);
        } else if (!corner(k - 1) && !corner(k)) {   // plain leg
            SphereRouteChain ch; ch.kind = 1; ch.vertex = k; ch.first = uint32_t(plan.candidates.size()); ch.count = 1;
            SphereRouteCandidate c; c.first = uint32_t(plan.pieces.size());
            legPieces(plan.pieces, V(k - 1), V(k), normal[size_t(k)], prm.maxPieceChord);
            c.count = uint32_t(plan.pieces.size()) - c.first;
            c.startCell = route.vertices[size_t(k - 1)]; c.endCell = route.vertices[size_t(k)];
            plan.candidates.push_back(c);
            plan.chains.push_back(ch);
        }
        if (!corner(k)) continue;
        // corner k: chain from the boundary on leg k to the boundary on leg k + 1
        SphereRouteChain ch; ch.kind = 0; ch.vertex = k; ch.first = uint32_t(plan.candidates.size());
        Vec3 S, E; int sc = -1, ec = -1;
        boundary(k, k, S, sc);
        boundary(k + 1, k, E, ec);
        const Vec3 v = V(k), u1 = spatial::sphereTangentToward(v, V(k - 1)), u2 = spatial::sphereTangentToward(v, V(k + 1));
        const Fixed c2 = fxClamp(u1.dot(u2), -one, one);
        const Fixed sinA = fxSqrt((one - c2) / 2), cosA = fxSqrt((one + c2) / 2);
        const Fixed shareIn = corner(k - 1) ? Fixed::fromRatio(15, 32) : Fixed::fromRatio(31, 32);
        const Fixed shareOut = corner(k + 1) ? Fixed::fromRatio(15, 32) : Fixed::fromRatio(31, 32);
        const Fixed dMax = fxMin(sphereRouteChord(v, V(k - 1)) * shareIn, sphereRouteChord(v, V(k + 1)) * shareOut);
        Fixed lastD = -one;
        if (prm.radius > Fixed{} && !(cosA < tiny) && !(sinA < tiny)) {
            Fixed r = prm.radius;
            for (uint32_t tr = 0; tr < prm.tries; ++tr, r = r / 2) {
                const Fixed d = fxMin(r * cosA / sinA, dMax);
                if (d < minD) break;
                if (d == lastD) continue;
                lastD = d;
                SphereRouteCandidate c; c.first = uint32_t(plan.pieces.size()); c.startCell = sc; c.endCell = ec;
                c.sharp = false; c.tangent = d; c.radius = d * sinA / cosA;
                const Vec3 g1 = v + u1 * d, g2 = v + u2 * d;
                legPieces(plan.pieces, S, fxNormalize(g1), normal[size_t(k)], prm.maxPieceChord);
                filletPieces(plan.pieces, k, g1, v, g2, sinA);
                legPieces(plan.pieces, fxNormalize(g2), E, normal[size_t(k + 1)], prm.maxPieceChord);
                c.count = uint32_t(plan.pieces.size()) - c.first;
                plan.candidates.push_back(c);
            }
        }
        SphereRouteCandidate c; c.first = uint32_t(plan.pieces.size()); c.startCell = sc; c.endCell = ec;
        legPieces(plan.pieces, S, v, normal[size_t(k)], prm.maxPieceChord);
        legPieces(plan.pieces, v, E, normal[size_t(k + 1)], prm.maxPieceChord);
        c.count = uint32_t(plan.pieces.size()) - c.first;
        plan.candidates.push_back(c);
        ch.count = uint32_t(plan.candidates.size()) - ch.first;
        plan.chains.push_back(ch);
    }
    return plan;
}
// Walk of one candidate chain.
inline SphereLine walkSmoothCandidate(SphereNavigation& nav, const SphereRoutePlan& plan, size_t c, std::vector<int>* cells = nullptr) {
    const SphereRouteCandidate& k = plan.candidates[c];
    return sphereRouteWalk(nav, plan.pieces.data() + k.first, k.count, k.startCell, k.endCell, cells);
}
// Every candidate's walk (the batch the GPU twin runs: GpuSphereRoutes::encodeWalk*).
inline std::vector<SphereLine> walkSmoothCandidates(SphereNavigation& nav, const SphereRoutePlan& plan) {
    std::vector<SphereLine> out;
    for (size_t c = 0; c < plan.candidates.size(); ++c) out.push_back(walkSmoothCandidate(nav, plan, c));
    return out;
}
// The route from per-candidate clearance (clear(c): candidate c's walk is clear); the chosen walks are re-run for
// the cell list.
inline SphereSmoothRoute assembleSmoothRoute(SphereNavigation& nav, const SphereRoute& route, const SphereRoutePlan& plan,
                                             const std::function<bool(size_t)>& clear) {
    SphereSmoothRoute r;
    r.cell = sphereQ16(nav.minStepChord());
    if (route.vertices.empty()) return r;
    r.startDir = nav.cellDir(route.vertices.front()); r.endDir = nav.cellDir(route.vertices.back());
    r.cells.push_back(route.vertices.front());
    auto append = [&](const SphereRoutePiece& p) {
        SphereRoutePiece q = p;
        q.start = r.length;
        r.length += q.length;
        r.pieces.push_back(q);
    };
    for (const SphereRouteChain& ch : plan.chains) {
        if (ch.kind == 2) {
            for (uint32_t k = 0; k < ch.count; ++k) append(plan.pieces[ch.first + k]);
            r.cells.push_back(route.vertices[size_t(ch.vertex)]);
            continue;
        }
        size_t pick = ch.first + ch.count - 1;
        uint32_t tried = 0;
        bool ok = false;
        for (uint32_t k = 0; k < ch.count; ++k) {
            ++tried;
            if (clear(ch.first + k)) { pick = ch.first + k; ok = true; break; }
        }
        const SphereRouteCandidate& c = plan.candidates[pick];
        for (uint32_t k = 0; k < c.count; ++k) append(plan.pieces[c.first + k]);
        std::vector<int> walk;
        if (ok) {
            walkSmoothCandidate(nav, plan, pick, &walk);
        } else if (ch.kind == 1) {   // plain leg: the route's own line walk (or path step) between the two vertices
            ++r.unverified;
            const int a = route.vertices[size_t(ch.vertex) - 1], b = route.vertices[size_t(ch.vertex)];
            if (!nav.lineWalk(a, b, &walk).clear) walk = {a, b};
        } else {
            r.failedCorners.push_back(ch.vertex);
            walk = {c.startCell};
        }
        r.cells.insert(r.cells.end(), walk.begin() + 1, walk.end());
        if (ch.kind == 0) {
            SphereCorner cr;
            cr.vertex = ch.vertex; cr.requested = plan.requested; cr.candidates = ch.count; cr.tried = tried;
            cr.sharp = c.sharp; cr.radius = c.radius; cr.tangent = c.tangent; cr.blocked = pick != ch.first;
            r.corners.push_back(cr);
        }
    }
    return r;
}
// A corner chain without a clear candidate (its sharp walk samples differently from lineWalk) is demoted: the
// vertex stays sharp and splits the chains, then the route is planned again (at most once per corner).
inline SphereSmoothRoute smoothRouteTurns(SphereNavigation& nav, const SphereRoute& route, const SphereSmoothParams& prm) {
    std::vector<uint8_t> demoted(route.vertices.size(), 0);
    for (uint32_t round = 0;; ++round) {
        const SphereRoutePlan plan = planSmoothRoute(nav, route, prm, demoted);
        SphereSmoothRoute r = assembleSmoothRoute(nav, route, plan, [&](size_t c) { return walkSmoothCandidate(nav, plan, c).clear; });
        r.replans = round;
        if (r.failedCorners.empty()) return r;
        for (int v : r.failedCorners) demoted[size_t(v)] = 1;
    }
}

// ---- following ----
struct SphereFollowParams {
    // 0: derived from the route's cell step chord: lookahead 2 cells, corridor 3/2, window back 1 / ahead 4,
    // arrive 1/4 cell.
    Fixed lookahead, corridor, searchBack, searchAhead, arriveRadius;
    SteerParams steer;              // maxSpeed, slowRadius (Steering.h); speeds in unit-sphere units per second
};
struct SphereFollow {
    Fixed progress, offset, speed;  // distance along the route of the nearest point, chord to it, desired speed
    size_t piece = 0;
    Vec3 nearest, target, heading;  // heading: unit tangent at the agent toward the target
    bool replan = false;            // the agent left the corridor (offset > corridor) or the route is empty
    bool arrived = false;           // within arriveRadius of the route end
    bool linkReady = false;         // the next link hop's takeoff is within arriveRadius: travel the link
    size_t link = 0;                // that link piece (landing: its p2, distance start + length)
};
inline Fixed sphereFollowDefault(Fixed v, Fixed cell, int64_t num, int64_t den) { return v > Fixed{} ? v : cell * Fixed::fromRatio(num, den); }
// Unit direction moved `dist` along unit tangent `heading` (normalised tangent step, trig-free).
inline Vec3 sphereStepAlong(const Vec3& dir, const Vec3& heading, Fixed dist) { return fxNormalize(dir + heading * dist); }

inline SphereFollow followSphereRoute(const SphereSmoothRoute& r, const Vec3& agent, Fixed progress, const SphereFollowParams& prm) {
    SphereFollow f;
    f.progress = progress;
    if (r.pieces.empty()) {
        f.nearest = f.target = r.startDir;
        f.offset = sphereRouteChord(agent, r.startDir);
        f.arrived = !(sphereFollowDefault(prm.arriveRadius, r.cell, 1, 4) < f.offset);
        f.replan = !f.arrived && sphereFollowDefault(prm.corridor, r.cell, 3, 2) < f.offset;
        return f;
    }
    const Fixed look = sphereFollowDefault(prm.lookahead, r.cell, 2, 1), corridor = sphereFollowDefault(prm.corridor, r.cell, 3, 2);
    const Fixed back = sphereFollowDefault(prm.searchBack, r.cell, 1, 1), ahead = sphereFollowDefault(prm.searchAhead, r.cell, 4, 1);
    const Fixed arrive = sphereFollowDefault(prm.arriveRadius, r.cell, 1, 4);
    progress = fxClamp(progress, Fixed{}, r.length);
    auto raw = [](Fixed v) { return int64_t(v.bits()); };
    // nearest point: pieces overlapping [progress - back, progress + ahead], not past the next link hop
    int64_t best = INT64_MAX;
    Fixed bestS = progress;
    const size_t k0 = sphereRoutePieceAt(r.pieces, fxMax(progress - back, Fixed{}));
    for (size_t k = k0; k < r.pieces.size(); ++k) {
        const SphereRoutePiece& p = r.pieces[k];
        if (progress + ahead < p.start) break;
        if (p.kind == kSphereRouteLink) { if (!(p.start + p.length <= progress)) break; continue; }
        const Vec3 e0 = fxNormalize(sphereRoutePoint(p, p.t0)), e1 = fxNormalize(sphereRoutePoint(p, p.t1));
        const int64_t bx = raw(e1.x) - raw(e0.x), by = raw(e1.y) - raw(e0.y), bz = raw(e1.z) - raw(e0.z);
        const int64_t ax = raw(agent.x) - raw(e0.x), ay = raw(agent.y) - raw(e0.y), az = raw(agent.z) - raw(e0.z);
        const int64_t den = bx * bx + by * by + bz * bz, num = std::clamp<int64_t>(ax * bx + ay * by + az * bz, 0, den);
        const Fixed s = p.start + (den > 0 ? p.length * Fixed::fromRatio(num, den) : Fixed{});
        const Vec3 q = sampleSmoothRoute(r, s).dir;
        const int64_t dx = raw(agent.x) - raw(q.x), dy = raw(agent.y) - raw(q.y), dz = raw(agent.z) - raw(q.z);
        const int64_t d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best) { best = d2; bestS = s; }
    }
    f.progress = bestS;
    const SpherePose here = sampleSmoothRoute(r, bestS);
    f.piece = here.segment;
    f.nearest = here.dir;
    f.offset = best == INT64_MAX ? sphereRouteChord(agent, here.dir) : sphereQ16(sphereNavIsqrt(uint64_t(best)));
    f.replan = corridor < f.offset;
    // lookahead target, clamped to the end and to the next link takeoff
    Fixed tgt = fxMin(bestS + look, r.length);
    bool toLink = false;
    for (size_t k = here.segment; k < r.pieces.size() && r.pieces[k].start <= tgt; ++k)
        if (r.pieces[k].kind == kSphereRouteLink && !(r.pieces[k].start + r.pieces[k].length <= bestS)) {
            tgt = fxMax(r.pieces[k].start, bestS); toLink = true; f.link = k; break;
        }
    f.target = sampleSmoothRoute(r, tgt).dir;
    f.heading = spatial::sphereTangentToward(agent, f.target);
    if (f.heading == Vec3{}) f.heading = here.heading;
    const Fixed toEnd = sphereRouteChord(agent, r.endDir);
    f.arrived = !(arrive < toEnd);
    f.linkReady = toLink && !(arrive < sphereRouteChord(agent, f.target));
    f.speed = prm.steer.maxSpeed;
    if (!toLink && prm.steer.slowRadius > Fixed{} && toEnd < prm.steer.slowRadius) f.speed = prm.steer.maxSpeed * (toEnd / prm.steer.slowRadius);
    if (f.arrived) f.speed = Fixed{};
    return f;
}

} // namespace aiverse::nav
