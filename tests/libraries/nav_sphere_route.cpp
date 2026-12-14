// NAV planet polish (4.1.0): smooth planet routes and route following (SphereRoute.h) on the cube-sphere and the
// geodesic grid, open and with obstacles and off-mesh links:
//  - no corner chain is left without a clear candidate (demotion loop), the route's cell walk is legal (surface
//    steps, link hops only at link legs), starts on the start cell and ends on the goal; dense independent samples
//    (1/16 cell) in blocked cells are counted and never exceed those of the sharp-corner route (grazes inherited from
//    the line walks' sampling density);
//  - curvature: the discrete geodesic curvature of every fillet stays within 1 / achieved radius (+ measured
//    gnomonic / rounding margin); achieved radius <= requested, and equal to it on open maps unless clamped;
//  - length >= the straight chord start -> goal, <= the sharp-corner route + the documented fillet overhead;
//  - heading continuity at every piece join except sharp corners (and link hops);
//  - links: never smoothed across (no corner on a link vertex, link pieces kept);
//  - batch walks + assemble == lazy smoothRouteTurns (the GPU twin's path), repeat runs bit-identical;
//  - follower: from perturbed starts reaches the goal (link hops travelled), never re-plans on the way; an agent
//    pushed off the corridor gets the re-plan signal.
#include "engine/nav/SphereRoute.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

using namespace aiverse;
using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; if (failures < 40) std::printf("FAIL %s\n", what.c_str()); } }
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };
double msSince(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }

struct D3 { double x, y, z; };
D3 d3(const Vec3& v) { return {v.x.toDouble(), v.y.toDouble(), v.z.toDouble()}; }
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 sub(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 scale(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
D3 unit(D3 a) { const double l = std::sqrt(dot(a, a)); return l > 0 ? scale(a, 1 / l) : a; }
double angle(D3 a, D3 b) { return std::acos(std::max(-1.0, std::min(1.0, dot(unit(a), unit(b))))); }

std::vector<uint8_t> randomCosts(Rng& r, int n, uint32_t blockedPct) {
    std::vector<uint8_t> c(static_cast<size_t>(n));
    for (auto& x : c) { const uint32_t k = r.next() % 100; x = k < blockedPct ? 0 : uint8_t(1 + (k % 7 == 0 ? r.next() % 3 : 0)); }
    return c;
}
int openCell(Rng& r, SphereNavigation& nav) { for (;;) { const int c = int(r.next() % uint32_t(nav.cellCount())); if (nav.open(c)) return c; } }
GridLinks randomLinks(Rng& r, SphereNavigation& nav, int count) {
    std::vector<GridLink> ls;
    for (int i = 0; i < count; ++i) {
        GridLink l;
        l.from = uint32_t(openCell(r, nav)); do l.to = uint32_t(openCell(r, nav)); while (l.to == l.from);
        l.cost = nav.minStepChord() * 2; l.bidirectional = true; l.enabled = true;
        ls.push_back(l);
    }
    return GridLinks(uint32_t(nav.cellCount()), ls);
}

struct Stats {
    size_t routes = 0, corners = 0, filleted = 0, clamped = 0, blocked = 0, sharp = 0, linkHops = 0, joins = 0, sharpJoins = 0;
    size_t unverified = 0, demotions = 0, denseBad = 0, denseBadSharp = 0, candidates = 0, walksSamples = 0, followers = 0, followTicks = 0, replans = 0, denseSamples = 0;
    double maxCurvRatio = 0, maxJoinAngle = 0, maxOverhead = 0, maxFollowOffset = 0, minLowerMargin = 1e9, sumSaved = 0;
    double tSmooth = 0, tSharp = 0;
};

bool sameRoute(const SphereSmoothRoute& a, const SphereSmoothRoute& b) {
    if (a.pieces.size() != b.pieces.size() || a.cells != b.cells || a.length != b.length || a.corners.size() != b.corners.size()) return false;
    for (size_t k = 0; k < a.pieces.size(); ++k) {
        const auto &p = a.pieces[k], &q = b.pieces[k];
        if (p.kind != q.kind || !(p.p0 == q.p0) || !(p.p1 == q.p1) || !(p.p2 == q.p2) || p.w != q.w || p.t0 != q.t0 || p.t1 != q.t1 || p.start != q.start ||
            p.length != q.length || !(p.normal == q.normal))
            return false;
    }
    for (size_t k = 0; k < a.corners.size(); ++k) if (a.corners[k].radius != b.corners[k].radius || a.corners[k].sharp != b.corners[k].sharp) return false;
    return true;
}

void checkRoute(SphereNavigation& nav, const SpherePath& path, const SphereRoute& route, Real radius, bool open, const std::string& at, Stats& st) {
    SphereSmoothParams prm; prm.radius = radius;
    auto t0 = std::chrono::steady_clock::now();
    const SphereSmoothRoute r = smoothRouteTurns(nav, route, prm);
    st.tSmooth += msSince(t0);
    SphereSmoothParams sp; sp.radius = Real{};
    t0 = std::chrono::steady_clock::now();
    const SphereSmoothRoute sharp = smoothRouteTurns(nav, route, sp);
    st.tSharp += msSince(t0);
    ++st.routes;
    check(r.failedCorners.empty() && sharp.failedCorners.empty(), at + " no failed corner chain");
    st.unverified += r.unverified; st.demotions += r.replans;
    // batch walks + assemble == lazy; repeat identical
    {
        std::vector<uint8_t> demoted(route.vertices.size(), 0);
        SphereSmoothRoute b;
        for (;;) {   // the GPU twin's loop: batch walks, assemble, demote failed corners
            const SphereRoutePlan plan = planSmoothRoute(nav, route, prm, demoted);
            const auto walks = walkSmoothCandidates(nav, plan);
            st.candidates += walks.size();
            for (const auto& w : walks) st.walksSamples += w.samples;
            b = assembleSmoothRoute(nav, route, plan, [&](size_t c) { return walks[c].clear; });
            if (b.failedCorners.empty()) break;
            for (int v : b.failedCorners) demoted[size_t(v)] = 1;
        }
        check(sameRoute(b, r), at + " batch == lazy");
        check(sameRoute(smoothRouteTurns(nav, route, prm), r), at + " repeat identical");
    }
    // cells: legal walk start -> goal
    check(!r.cells.empty() && r.cells.front() == path.cells.front() && r.cells.back() == path.cells.back(), at + " cells start / goal");
    size_t links = 0;
    for (size_t k = 0; k < route.viaLink.size(); ++k) links += route.viaLink[k] != 0;
    size_t linkSteps = 0;
    for (size_t k = 1; k < r.cells.size(); ++k) {
        const int a = r.cells[k - 1], b = r.cells[k];
        check(nav.open(b), at + " cell open");
        if (nav.surfaceStep(a, b) == kSphereNavNone) {
            bool l = false;
            check(nav.stepCost(a, b, &l) != kSphereNavNone, at + " cell step legal");
            ++linkSteps;
        }
    }
    check(linkSteps <= links, at + " link steps only at link legs");
    size_t linkPieces = 0;
    for (const auto& p : r.pieces) linkPieces += p.kind == kSphereRouteLink;
    check(linkPieces == links, at + " link pieces kept");
    st.linkHops += links;
    for (const auto& c : r.corners) {
        check(!route.viaLink[size_t(c.vertex)] && !route.viaLink[size_t(c.vertex) + 1], at + " no corner across a link");
        ++st.corners;
        if (c.sharp) { ++st.sharp; continue; }
        ++st.filleted;
        check(c.radius <= c.requested + Real::fromRatio(1, 4096), at + " radius <= requested");
        const bool clampedHere = c.radius * Real::fromRatio(101, 100) < c.requested;
        st.clamped += clampedHere && !c.blocked;
        st.blocked += c.blocked;
        if (open) check(!c.blocked, at + " open map: no blocked fillet");
    }
    // dense independent samples in open cells
    const Real step = r.cell / 16;
    if (step > Real{})
        for (Real s{}; s <= r.length; s += step) {
            const SpherePose p = sampleSmoothRoute(r, s);
            if (r.pieces[p.segment].kind == kSphereRouteLink) continue;
            ++st.denseSamples;
            st.denseBad += !nav.open(nav.topology().cellFromDir(p.dir));
        }
    if (step > Real{})   // the same samples on the sharp-corner route (inherited from the line walks' sampling)
        for (Real s{}; s <= sharp.length; s += step) {
            const SpherePose p = sampleSmoothRoute(sharp, s);
            if (sharp.pieces[p.segment].kind != kSphereRouteLink && !nav.open(nav.topology().cellFromDir(p.dir))) ++st.denseBadSharp;
        }
    // length bounds
    const double lower = sphereRouteChord(r.startDir, r.endDir).toDouble(), eps = 4.0 / 65536.0;
    check(r.length.toDouble() + eps * double(r.pieces.size()) >= lower, at + " length >= chord");
    st.minLowerMargin = std::min(st.minLowerMargin, r.length.toDouble() - lower);
    double overhead = eps * double(r.pieces.size() + sharp.pieces.size());
    for (const auto& c : r.corners) overhead += std::pow(c.tangent.toDouble(), 3);
    const double over = r.length.toDouble() - sharp.length.toDouble();
    check(over <= overhead, at + " length <= sharp + overhead (" + std::to_string(over) + ")");
    st.maxOverhead = std::max(st.maxOverhead, over);
    st.sumSaved += -over;
    // curvature of every fillet
    for (const auto& c : r.corners) {
        if (c.sharp) continue;
        double s0 = 1e9, s1 = -1;
        for (const auto& p : r.pieces) if (p.kind == kSphereRouteFillet && p.corner == c.vertex) { s0 = std::min(s0, p.start.toDouble()); s1 = std::max(s1, (p.start + p.length).toDouble()); }
        // geodesic curvature from the headings: (h_{i+1} - h_i) . (P x h) / arc, P x h the in-surface normal
        const int K = 12;
        std::vector<D3> pts, hs;
        for (int i = 0; i <= K; ++i) {
            const SpherePose ps = sampleSmoothRoute(r, Real::fromRatio(int64_t((s0 + (s1 - s0) * i / K) * 65536.0), 65536));
            pts.push_back(d3(ps.dir)); hs.push_back(d3(ps.heading));
        }
        double kmax = 0;
        for (int i = 0; i < K; ++i) {
            const D3 P = unit(D3{pts[size_t(i)].x + pts[size_t(i) + 1].x, pts[size_t(i)].y + pts[size_t(i) + 1].y, pts[size_t(i)].z + pts[size_t(i) + 1].z});
            const D3 H = unit(D3{hs[size_t(i)].x + hs[size_t(i) + 1].x, hs[size_t(i)].y + hs[size_t(i) + 1].y, hs[size_t(i)].z + hs[size_t(i) + 1].z});
            const D3 nrm{P.y * H.z - P.z * H.y, P.z * H.x - P.x * H.z, P.x * H.y - P.y * H.x};
            const double ds = angle(pts[size_t(i)], pts[size_t(i) + 1]);
            if (ds > 0) kmax = std::max(kmax, std::fabs(dot(sub(hs[size_t(i) + 1], hs[size_t(i)]), nrm)) / ds);
        }
        const double ratio = kmax * c.radius.toDouble();
        st.maxCurvRatio = std::max(st.maxCurvRatio, ratio);
        check(ratio <= 1.12, at + " curvature bound (" + std::to_string(ratio) + ") r=" + std::to_string(c.radius.toDouble()) + " d=" + std::to_string(c.tangent.toDouble()) + " cell=" + std::to_string(r.cell.toDouble()) + " len=" + std::to_string(s1 - s0));
    }
    // heading continuity at joins
    for (size_t k = 1; k < r.pieces.size(); ++k) {
        const auto &a = r.pieces[k - 1], &b = r.pieces[k];
        if (a.kind == kSphereRouteLink || b.kind == kSphereRouteLink) continue;
        const D3 ha = d3(sphereRoutePose(a, a.t1).heading), hb = d3(sphereRoutePose(b, b.t0).heading);
        const double ang = angle(ha, hb);
        if (a.kind == kSphereRouteLeg && b.kind == kSphereRouteLeg && !(a.normal == b.normal)) { ++st.sharpJoins; continue; }   // sharp corner
        ++st.joins;
        st.maxJoinAngle = std::max(st.maxJoinAngle, ang);
        check(ang < 0.005, at + " heading continuous at join (" + std::to_string(ang) + ")");
    }
    // follower from perturbed starts
    Rng rr{uint64_t(r.cells.size()) * 7919u + 13u};
    for (int f = 0; f < 3; ++f) {
        ++st.followers;
        SphereFollowParams fp;
        fp.steer.maxSpeed = r.cell; fp.steer.slowRadius = r.cell;
        const Vec3 east = fxNormalize(fxCross(r.startDir, Vec3{Real{}, Real::fromInt(1), Real::fromRatio(1, 3)}));
        const Vec3 north = fxNormalize(fxCross(r.startDir, east));
        const int64_t ex = int64_t(rr.next() % 1001) - 500, ny = int64_t(rr.next() % 1001) - 500;
        Vec3 agent = fxNormalize(r.startDir + (east * Real::fromRatio(ex, 1000) + north * Real::fromRatio(ny, 1000)) * (r.cell / 2));
        Real progress{};
        const Real dt = Real::fromRatio(1, 10);
        const int maxTicks = int(r.length.toDouble() / (r.cell.toDouble() * 0.1) * 3) + 400;
        bool arrived = false, replan = false;
        int t = 0;
        for (; t < maxTicks && !arrived; ++t) {
            const SphereFollow fw = followSphereRoute(r, agent, progress, fp);
            progress = fw.progress;
            st.maxFollowOffset = std::max(st.maxFollowOffset, fw.offset.toDouble() / r.cell.toDouble());
            replan = replan || fw.replan;
            if (fw.arrived) { arrived = true; break; }
            if (fw.linkReady) {
                const SphereRoutePiece& lp = r.pieces[fw.link];
                agent = fxNormalize(lp.p2); progress = lp.start + lp.length;
                continue;
            }
            agent = sphereStepAlong(agent, fw.heading, fw.speed * dt);
        }
        st.followTicks += size_t(t);
        check(arrived, at + " follower arrives (" + std::to_string(f) + ")");
        check(!replan, at + " follower stays in the corridor");
    }
    // pushed off the corridor: re-plan signal
    if (r.length > r.cell * 2) {
        const SpherePose mid = sampleSmoothRoute(r, r.length / 2);
        const Vec3 side = fxNormalize(fxCross(mid.dir, mid.heading));
        const Vec3 off = sphereStepAlong(mid.dir, side, r.cell * 3);
        double nearestRoute = 1e9;   // only where no other part of the route passes near the pushed agent
        for (Real s{}; s <= r.length; s += r.cell / 4) nearestRoute = std::min(nearestRoute, sphereRouteChord(off, sampleSmoothRoute(r, s).dir).toDouble());
        if (nearestRoute > 2 * r.cell.toDouble()) {
            const SphereFollow fw = followSphereRoute(r, off, r.length / 2, SphereFollowParams{});
            check(fw.replan, at + " re-plan when off the corridor");
            st.replans += fw.replan;
        }
    }
}

void runTopology(const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Stats& st) {
    const double curv0 = st.maxCurvRatio;
    st.maxCurvRatio = 0;
    Rng r{seed};
    SphereNavigation nav(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 4; ++pass) {
        const bool open = pass == 0;
        nav.setCellCosts(open ? std::vector<uint8_t>(size_t(N), 1) : randomCosts(r, N, pass == 1 ? 12 : pass == 2 ? 25 : 15));
        nav.setLinks(pass == 3 ? randomLinks(r, nav, 6) : GridLinks(uint32_t(N), {}));
        const Real cell = sphereQ16(nav.minStepChord());
        for (int q = 0; q < 14; ++q) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            const SpherePath p = nav.findPath(s, g);
            if (!p.reached || p.cells.size() < 2) continue;
            const SphereRoute route = nav.smoothPath(p, 48);
            const Real radius = cell * Real::fromRatio(int64_t(3 + q % 4), 2);   // 1.5 .. 3 cells
            checkRoute(nav, p, route, radius, open, name + " pass " + std::to_string(pass) + " q " + std::to_string(q), st);
        }
    }
    std::printf("%s: cell step %.4f, max kappa * achieved radius %.4f\n", name.c_str(), sphereQ16(nav.minStepChord()).toDouble(), st.maxCurvRatio);
    st.maxCurvRatio = std::max(st.maxCurvRatio, curv0);
}
} // namespace

int main() {
    Stats st;
    const auto t0 = std::chrono::steady_clock::now();
    {
        spatial::CubeSphereTopology cube(12);
        spatial::GeodesicSphere geo(11);
        spatial::CubeSphereTopology cubeBig(40);
        spatial::GeodesicSphere geoBig(36);
        runTopology(cube, "cube(12)", 11, st);
        runTopology(geo, "geodesic(11)", 22, st);
        runTopology(cubeBig, "cube(40)", 33, st);
        runTopology(geoBig, "geodesic(36)", 44, st);
    }
    std::printf("routes: %zu (%zu link hops), %zu candidate chains walked (%zu samples), demotion rounds %zu, plain-leg fallbacks %zu; dense samples %zu "
                "(%zu in blocked cells; sharp-corner routes: %zu)\n", st.routes, st.linkHops, st.candidates, st.walksSamples, st.demotions, st.unverified, st.denseSamples, st.denseBad, st.denseBadSharp);
    std::printf("corners: %zu, filleted %zu (clamped by legs %zu, smaller radius after a blocked walk %zu), sharp %zu\n", st.corners, st.filleted,
                st.clamped, st.blocked, st.sharp);
    std::printf("curvature: max kappa * achieved radius %.4f; joins: %zu continuous (max %.5f rad), %zu sharp corners\n", st.maxCurvRatio, st.joins,
                st.maxJoinAngle, st.sharpJoins);
    std::printf("length: min margin over the chord %.6f, max overhead vs sharp %.7f, total saved vs sharp %.5f\n", st.minLowerMargin, st.maxOverhead, st.sumSaved);
    std::printf("follow: %zu runs arrived (%zu ticks), max offset %.3f cells, %zu off-corridor re-plan signals\n", st.followers, st.followTicks,
                st.maxFollowOffset, st.replans);
    std::printf("time: smooth routes %.2f ms per route (sharp %.2f ms), total %.0f ms\n", st.tSmooth / double(std::max<size_t>(st.routes, 1)),
                st.tSharp / double(std::max<size_t>(st.routes, 1)), msSince(t0));
    // float build: dense samples that land exactly on a cell edge may round into the blocked neighbour (<= 1 in 10^4)
    const size_t grazeSlack = kDeterministicSimulation ? 0 : st.denseSamples / 10000;
    check(st.denseBad <= st.denseBadSharp + grazeSlack, "smoothing adds no blocked-cell grazes over the sharp route");
    if (failures) { std::printf("nav_sphere_route: %d FAILURES\n", failures); return 1; }
    std::printf("nav_sphere_route: PASS\n");
    return 0;
}
