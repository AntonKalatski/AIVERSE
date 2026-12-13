// NAV stage 3e: planet navigation over spherical cell topologies (SphereNavigation.h), on the cube-sphere
// (CubeSphereTopology) and the icosahedral geodesic grid (GeodesicSphere), without the map grid:
//  - every legal step and its cost follow the documented rule (independent re-derivation from the topology);
//  - A* cost == brute-force O(n^2) Dijkstra over the same rule, reachability equal, paths legal; the heuristic table
//    is a lower bound of the true cost to the goal at every cell (admissible), also with off-mesh links;
//  - cube-sphere corners: the eight corner cells have 7 neighbours, paths around them equal Dijkstra;
//  - HPA*: legal paths, reachability == Dijkstra, cost >= optimal; links between clusters are used;
//  - flow fields (multi-goal) == brute-force reverse Dijkstra; descent always reaches a goal at the field's cost;
//  - great-circle smoothing: every kept arc is a clear line walk, the expanded walk is a legal cell path whose cost
//    never exceeds the original, the chord length never increases, link hops are kept; pose sampling along arcs.
#include "engine/nav/SphereNavigation.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

using namespace aiverse;
using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; if (failures < 40) std::printf("FAIL %s\n", what.c_str()); } }
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };
double msSince(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }

// Independent reference graph: the documented step rule straight from the topology.
struct RefGraph {
    std::vector<std::vector<std::pair<int, uint32_t>>> out;
};
RefGraph referenceGraph(const spatial::SphereCellTopology& t, const std::vector<uint8_t>& cost, const GridLinks* links) {
    RefGraph g;
    const int n = t.cellCount();
    g.out.resize(size_t(n));
    const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&t);
    for (int u = 0; u < n; ++u) {
        if (!cost[size_t(u)]) continue;
        int nb[8];
        const int k = t.neighbors(u, nb);
        for (int i = 0; i < k; ++i) {
            const int v = nb[i];
            if (!cost[size_t(v)]) continue;
            if (cube) {   // diagonal: both side cells open
                const auto& cs = cube->cubeSphere();
                bool ok = true;
                for (int dx : {-1, 1}) for (int dy : {-1, 1})
                    if (cs.neighbor(u, dx, dy) == v) {
                        const int a = cs.neighbor(u, dx, 0), b = cs.neighbor(u, 0, dy);
                        ok = a >= 0 && b >= 0 && cost[size_t(a)] && cost[size_t(b)];
                    }
                if (!ok) continue;
            }
            g.out[size_t(u)].push_back({v, uint32_t((t.stepChord(u, v) + 1) * cost[size_t(v)])});
        }
        if (links) links->forOut(uint32_t(u), [&](uint32_t e) {
            const auto& x = links->edge(e);
            if (links->enabled(e) && cost[x.to]) g.out[size_t(u)].push_back({int(x.to), x.cost});
        });
    }
    return g;
}
// O(n^2) Dijkstra (array scan), multi-source; reverse = costs to the sources.
std::vector<uint64_t> bruteDijkstra(const RefGraph& g, const std::vector<int>& src, bool reverse) {
    const size_t n = g.out.size();
    std::vector<std::vector<std::pair<int, uint32_t>>> rev;
    if (reverse) { rev.resize(n); for (size_t u = 0; u < n; ++u) for (auto [v, c] : g.out[u]) rev[size_t(v)].push_back({int(u), c}); }
    const auto& adj = reverse ? rev : g.out;
    std::vector<uint64_t> d(n, UINT64_MAX);
    std::vector<uint8_t> done(n, 0);
    for (int s : src) d[size_t(s)] = 0;
    for (;;) {
        size_t u = n;
        for (size_t i = 0; i < n; ++i) if (!done[i] && d[i] != UINT64_MAX && (u == n || d[i] < d[u])) u = i;
        if (u == n) break;
        done[u] = 1;
        for (auto [v, c] : adj[u]) d[size_t(v)] = std::min(d[size_t(v)], d[u] + c);
    }
    return d;
}
bool legalPath(SphereNavigation& nav, const SpherePath& p, uint64_t* cost) {
    uint64_t c = 0;
    for (size_t k = 1; k < p.cells.size(); ++k) {
        const uint32_t s = nav.stepCost(p.cells[k - 1], p.cells[k]);
        if (s == kSphereNavNone) return false;
        c += s;
    }
    if (cost) *cost = c;
    return true;
}
std::vector<uint8_t> randomCosts(Rng& r, int n, uint32_t blockedPct) {
    std::vector<uint8_t> c(static_cast<size_t>(n));
    for (auto& x : c) { const uint32_t k = r.next() % 100; x = k < blockedPct ? 0 : uint8_t(1 + (k % 5 == 0 ? r.next() % 4 : 0)); }
    return c;
}
int openCell(Rng& r, SphereNavigation& nav) { for (;;) { const int c = int(r.next() % uint32_t(nav.cellCount())); if (nav.open(c)) return c; } }
double chordLen(SphereNavigation& nav, int a, int b) {
    const auto& p = nav.centre(a), &q = nav.centre(b);
    const double dx = double(p[0]) - q[0], dy = double(p[1]) - q[1], dz = double(p[2]) - q[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
GridLinks randomLinks(Rng& r, SphereNavigation& nav, int count) {
    std::vector<GridLink> ls;
    for (int i = 0; i < count; ++i) {
        GridLink l;
        l.from = uint32_t(openCell(r, nav)); do l.to = uint32_t(openCell(r, nav)); while (l.to == l.from);
        l.cost = i % 3 == 0 ? 50 + r.next() % 400 : nav.minStepChord() * (2 + r.next() % 30);   // cheap teleports and slow ferries
        l.bidirectional = i % 2 == 0;
        l.enabled = i % 7 != 3;
        ls.push_back(l);
    }
    return GridLinks(uint32_t(nav.cellCount()), ls);
}

struct Counts { size_t unreachable = 0, pairs = 0, reached = 0, hpa = 0, hpaUsed = 0, linkSteps = 0, flows = 0, descents = 0, smooth = 0, shortened = 0, lines = 0; double hpaRatio = 0; };

void runTopology(const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Counts& n) {
    Rng r{seed};
    SphereNavigation nav(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 3; ++pass) {   // pass 1: with off-mesh links, pass 2: also 42% blocked (unreachable goals)
        const std::string at = name + (pass == 1 ? " links" : pass == 2 ? " dense" : "");
        nav.setCellCosts(randomCosts(r, N, pass == 2 ? 42 : 14));
        if (pass) nav.setLinks(randomLinks(r, nav, pass == 2 ? 30 : 12));
        else nav.setLinks(GridLinks(uint32_t(N), {}));
        const RefGraph ref = referenceGraph(topo, [&] { std::vector<uint8_t> c(static_cast<size_t>(N)); for (int i = 0; i < N; ++i) c[size_t(i)] = nav.cellCost(i); return c; }(),
                                            pass ? &nav.links() : nullptr);
        // step table == reference rule (same order)
        const CellStepTable& t = nav.stepTable();
        bool same = true;
        for (int u = 0; u < N && same; ++u) {
            const auto& o = ref.out[size_t(u)];
            same = t.first[size_t(u) + 1] - t.first[size_t(u)] == o.size();
            for (size_t k = 0; same && k < o.size(); ++k) same = int(t.steps[t.first[size_t(u)] + k][0]) == o[k].first && t.steps[t.first[size_t(u)] + k][1] == o[k].second;
        }
        check(same, at + " step table == documented rule");
        // A* vs brute-force Dijkstra; heuristic admissible
        nav.buildHpa(name == "cube" ? 8 : 4);
        for (int q = 0; q < 14; ++q) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            const auto d = bruteDijkstra(ref, {s}, false);
            const SpherePath p = nav.findPath(s, g);
            uint64_t pc = 0;
            check(legalPath(nav, p, &pc) && p.cells.front() == s, at + " legal path");
            check(p.reached == (d[size_t(g)] != UINT64_MAX), at + " reachability");
            if (!p.reached) ++n.unreachable;
            if (p.reached) { check(p.cost == d[size_t(g)] && pc == p.cost && p.cells.back() == g, at + " A* cost == Dijkstra"); ++n.reached; }
            for (size_t k = 0; k < p.viaLink.size(); ++k) n.linkSteps += p.viaLink[k];
            const auto dt = bruteDijkstra(ref, {g}, true);
            const auto h = nav.heuristicTable(g);
            bool adm = true;
            for (int v = 0; v < N; ++v) if (dt[size_t(v)] != UINT64_MAX && h[size_t(v)] > dt[size_t(v)]) adm = false;
            check(adm, at + " heuristic admissible");
            // HPA*
            SphereHpaStats st;
            const SpherePath hp = nav.findPathHpa(s, g, &st);
            uint64_t hc = 0;
            check(legalPath(nav, hp, &hc) && hp.cells.front() == s, at + " HPA legal");
            check(hp.reached == p.reached, at + " HPA reachability " + std::to_string(s) + "->" + std::to_string(g));
            if (hp.reached && p.reached) {
                check(hp.cells.back() == g && hc == hp.cost && hp.cost >= p.cost, at + " HPA cost >= optimal");
                n.hpaRatio += p.cost ? double(hp.cost) / double(p.cost) : 1.0; ++n.hpa; n.hpaUsed += st.usedHierarchy;
            }
            // smoothing
            if (p.reached && p.cells.size() > 2) {
                const SphereRoute rt = nav.smoothPath(p, 32);
                SpherePath walk; walk.cells = rt.cells;
                uint64_t wc = 0;
                check(legalPath(nav, walk, &wc) && rt.cells.front() == s && rt.cells.back() == g, at + " smoothed walk legal");
                check(wc == rt.cost && rt.cost <= p.cost, at + " smoothed cost <= path cost");
                double before = 0, after = 0;
                for (size_t k = 1; k < p.cells.size(); ++k) before += chordLen(nav, p.cells[k - 1], p.cells[k]);
                for (size_t k = 1; k < rt.vertices.size(); ++k) after += chordLen(nav, rt.vertices[k - 1], rt.vertices[k]);
                check(after <= before + 1e-6, at + " smoothing never lengthens");
                for (size_t k = 1; k < rt.vertices.size(); ++k) {
                    // kept arcs are clear line walks unless they are the original single step
                    const bool step = nav.stepCost(rt.vertices[k - 1], rt.vertices[k]) != kSphereNavNone;
                    check(step || nav.lineWalk(rt.vertices[k - 1], rt.vertices[k]).clear, at + " kept arc visible");
                    if (rt.viaLink[k]) { bool l = false; nav.stepCost(rt.vertices[k - 1], rt.vertices[k], &l); check(l, at + " link hop kept"); }
                    ++n.lines;
                }
                ++n.smooth; n.shortened += rt.vertices.size() < p.cells.size();
                // pose sampling
                const Fixed total = nav.routeTurns(rt);
                const SpherePose p0 = nav.sampleRoute(rt, Fixed{}), p1 = nav.sampleRoute(rt, total + Fixed::fromRatio(1, 100));
                check(spatial::sphereArcTurns(p0.dir, nav.cellDir(s)) <= Fixed::fromRatio(1, 1000), at + " pose start");
                check(p1.end && spatial::sphereArcTurns(p1.dir, nav.cellDir(g)) <= Fixed::fromRatio(1, 1000), at + " pose end");
                const SpherePose pm = nav.sampleRoute(rt, total / 2);
                const Fixed dh = pm.dir.dot(pm.heading);
                check(pm.heading.lengthSq() > Fixed::fromRatio(1, 2) && dh.raw * dh.raw < 256 * 256,
                      at + " pose heading tangent " + std::to_string(pm.heading.lengthSq().raw) + " " + std::to_string(dh.raw) + " seg " + std::to_string(pm.segment) + "/" + std::to_string(rt.vertices.size()));
            }
            ++n.pairs;
        }
        // flow fields
        for (int q = 0; q < 3; ++q) {
            std::vector<int> goals;
            for (int k = 0; k < 1 + q * 2; ++k) goals.push_back(openCell(r, nav));
            const SphereFlowField f = nav.flowField(goals);
            const auto d = bruteDijkstra(ref, goals, true);
            bool eq = true;
            for (int v = 0; v < N; ++v) eq &= (d[size_t(v)] == UINT64_MAX ? SphereFlowField::kUnreachable : uint32_t(d[size_t(v)])) == f.value[size_t(v)];
            check(eq, at + " flow == Dijkstra");
            for (int k = 0; k < 40; ++k) {
                const int c = openCell(r, nav);
                if (f.value[size_t(c)] == SphereFlowField::kUnreachable) continue;
                const auto path = nav.flowFollow(f, c, size_t(N));
                SpherePath pp; pp.cells = path;
                uint64_t pc = 0;
                check(legalPath(nav, pp, &pc) && std::find(goals.begin(), goals.end(), path.back()) != goals.end() && pc == f.value[size_t(c)],
                      at + " descent reaches a goal at the field cost");
                ++n.descents;
            }
            ++n.flows;
        }
    }
}

void cubeCorners() {
    spatial::CubeSphereTopology topo(10);
    SphereNavigation nav(topo);
    const auto& cs = topo.cubeSphere();
    int sevens = 0;
    for (int c = 0; c < nav.cellCount(); ++c) { int nb[8]; sevens += topo.neighbors(c, nb) == 7; }
    check(sevens == 24, "cube corners: 24 cells (8 cube corners x 3 faces) with 7 neighbours");
    const RefGraph ref = referenceGraph(topo, std::vector<uint8_t>(size_t(nav.cellCount()), 1), nullptr);
    size_t faces = 0;
    for (int f = 0; f < 6; ++f) for (int corner = 0; corner < 4; ++corner) {
        const int x = corner & 1 ? 9 : 0, y = corner & 2 ? 9 : 0;
        const int a = cs.cellId(f, x, y);
        // to every cell within 3 rings of the corner on the other faces
        for (int g = 0; g < nav.cellCount(); ++g) {
            if (cs.cell(g).face == f || chordLen(nav, a, g) > 4.0 * nav.minStepChord()) continue;
            const SpherePath p = nav.findPath(a, g);
            const auto d = bruteDijkstra(ref, {a}, false);
            check(p.reached && p.cost == d[size_t(g)], "corner seam path == Dijkstra");
            ++faces;
        }
    }
    std::printf("cube corners: %d cells with 7 neighbours,", sevens);
    std::printf(" %zu seam paths around corners == Dijkstra\n", faces);
}

void bigPlanets() {
    for (int kind = 0; kind < 2; ++kind) {
        auto t0 = std::chrono::steady_clock::now();
        std::unique_ptr<spatial::SphereCellTopology> topo;
        if (kind == 0) topo = std::make_unique<spatial::CubeSphereTopology>(96);
        else topo = std::make_unique<spatial::GeodesicSphere>(80);
        const double tTopo = msSince(t0);
        Rng r{777u + uint32_t(kind)};
        t0 = std::chrono::steady_clock::now();
        SphereNavigation nav(*topo);
        nav.setCellCosts(randomCosts(r, nav.cellCount(), 12));
        nav.prepare();
        const double tBake = msSince(t0);
        t0 = std::chrono::steady_clock::now();
        nav.buildHpa(16);
        nav.hpaGraph();
        const double tHpa = msSince(t0);
        double tA = 0, tH = 0, tS = 0;
        uint64_t sA = 0, sH = 0, cA = 0, cH = 0;
        int q = 0;
        for (int k = 0; k < 12; ++k) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            t0 = std::chrono::steady_clock::now();
            const SpherePath p = nav.findPath(s, g);
            tA += msSince(t0);
            t0 = std::chrono::steady_clock::now();
            SphereHpaStats st;
            const SpherePath h = nav.findPathHpa(s, g, &st);
            tH += msSince(t0);
            check(p.reached == h.reached, "big reachability");
            if (!p.reached) continue;
            t0 = std::chrono::steady_clock::now();
            const SphereRoute rt = nav.smoothPath(p, 48);
            tS += msSince(t0);
            check(rt.cost <= p.cost, "big smoothing cost");
            sA += p.settled; sH += st.abstractSettled + st.refineSettled; cA += p.cost; cH += h.cost; ++q;
        }
        t0 = std::chrono::steady_clock::now();
        const SphereFlowField f = nav.flowField({openCell(r, nav), openCell(r, nav)});
        const double tF = msSince(t0);
        std::printf("big %s: %d cells; topology %.1f ms, bake %.1f ms, HPA* graph %.1f ms (%zu clusters); per query A* %.2f ms (%llu settled), "
                    "HPA* %.2f ms (%llu settled, cost x%.3f), smoothing %.2f ms; flow field %.1f ms\n",
                    kind ? "geodesic(80)" : "cube(96)", nav.cellCount(), tTopo, tBake, tHpa, nav.hpaTopology().clusters.size(), tA / 12,
                    (unsigned long long)(sA / std::max(q, 1)), tH / 12, (unsigned long long)(sH / std::max(q, 1)), cA ? double(cH) / double(cA) : 1.0, tS / std::max(q, 1), tF);
        (void)f;
    }
}
} // namespace

int main() {
    Counts n;
    spatial::CubeSphereTopology cube(12);
    spatial::GeodesicSphere geo(11);
    const auto t0 = std::chrono::steady_clock::now();
    runTopology(cube, "cube", 101, n);
    runTopology(geo, "geodesic", 202, n);
    std::printf("searches: %zu pairs (%zu reached, %zu unreachable) A* == Dijkstra, heuristic admissible; %zu link steps\n", n.pairs, n.reached, n.unreachable, n.linkSteps);
    std::printf("HPA*: %zu reached paths legal, reachability == Dijkstra, %zu hierarchical, mean cost x%.3f of optimal\n", n.hpa, n.hpaUsed,
                n.hpa ? n.hpaRatio / double(n.hpa) : 0.0);
    std::printf("flow: %zu fields == Dijkstra, %zu descents reach a goal at the field cost\n", n.flows, n.descents);
    std::printf("smoothing: %zu paths (%zu shortened), %zu kept arcs visible, cost and length never increase (%.0f ms)\n", n.smooth, n.shortened, n.lines, msSince(t0));
    cubeCorners();
    bigPlanets();
    if (failures) { std::printf("nav_sphere: %d FAILURES\n", failures); return 1; }
    std::printf("nav_sphere: PASS\n");
    return 0;
}
