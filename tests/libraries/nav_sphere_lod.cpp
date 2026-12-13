// NAV planet polish (4.1.0): level-of-detail planet search and incremental sphere HPA* (SphereNavigationLod.h,
// SphereNavigation.h), on the cube-sphere and the geodesic grid, with and without off-mesh links:
//  - LOD hierarchy: parent maps are cellFromDir of the lower level's centres, fineToLevel composes them (nested);
//    coarse classes follow the documented aggregate rule (open iff any fine member open); incremental edits through
//    the LOD == a fresh sync;
//  - corridor search: legal paths, reachability == full A* (fallback), cost >= optimal, corridor cost == Dijkstra
//    restricted to the corridor; A* over maskedTable (the GPU twin's table) == findPathInCorridor bit for bit;
//  - corridor flow fields == restricted reverse Dijkstra, descent reaches a goal at the field cost;
//  - incremental HPA* refresh after cost edits and link toggles == full rebuild (entrances, nodes, partners, intra
//    costs, query results), and it recomputes only a few clusters;
//  - big planets: settled cells and cost of plain A*, HPA* and LOD corridor search, refresh vs rebuild time.
#include "engine/nav/SphereNavigationLod.h"
#include <chrono>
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

std::vector<uint8_t> randomCosts(Rng& r, int n, uint32_t blockedPct) {
    std::vector<uint8_t> c(static_cast<size_t>(n));
    for (auto& x : c) { const uint32_t k = r.next() % 100; x = k < blockedPct ? 0 : uint8_t(1 + (k % 5 == 0 ? r.next() % 4 : 0)); }
    return c;
}
// Blocked "continents": random caps of blocked cells (long detours) on top of scattered noise.
std::vector<uint8_t> patchyCosts(Rng& r, SphereNavigation& nav, int caps, uint32_t noisePct) {
    std::vector<uint8_t> c = randomCosts(r, nav.cellCount(), noisePct);
    for (int k = 0; k < caps; ++k) {
        const int centre = int(r.next() % uint32_t(nav.cellCount()));
        const uint32_t radius = nav.minStepChord() * (3 + r.next() % 6);
        for (int v = 0; v < nav.cellCount(); ++v) if (sphereNavChord(nav.centre(v), nav.centre(centre)) <= radius) c[size_t(v)] = 0;
    }
    return c;
}
int openCell(Rng& r, SphereNavigation& nav) { for (;;) { const int c = int(r.next() % uint32_t(nav.cellCount())); if (nav.open(c)) return c; } }
GridLinks randomLinks(Rng& r, SphereNavigation& nav, int count) {
    std::vector<GridLink> ls;
    for (int i = 0; i < count; ++i) {
        GridLink l;
        l.from = uint32_t(openCell(r, nav)); do l.to = uint32_t(openCell(r, nav)); while (l.to == l.from);
        l.cost = i % 3 == 0 ? 50 + r.next() % 400 : nav.minStepChord() * (2 + r.next() % 30);
        l.bidirectional = i % 2 == 0; l.enabled = i % 7 != 3;
        ls.push_back(l);
    }
    return GridLinks(uint32_t(nav.cellCount()), ls);
}
bool legalPath(SphereNavigation& nav, const SpherePath& p, uint64_t* cost) {
    uint64_t c = 0;
    for (size_t k = 1; k < p.cells.size(); ++k) { const uint32_t s = nav.stepCost(p.cells[k - 1], p.cells[k]); if (s == kSphereNavNone) return false; c += s; }
    if (cost) *cost = c;
    return true;
}
// O(n^2) Dijkstra over a table (reference), multi-source.
std::vector<uint64_t> tableDijkstra(const CellStepTable& t, const std::vector<int>& src) {
    const size_t n = t.nodes();
    std::vector<uint64_t> d(n, UINT64_MAX);
    std::vector<uint8_t> done(n, 0);
    for (int s : src) d[size_t(s)] = 0;
    for (;;) {
        size_t u = n;
        for (size_t i = 0; i < n; ++i) if (!done[i] && d[i] != UINT64_MAX && (u == n || d[i] < d[u])) u = i;
        if (u == n) break;
        done[u] = 1;
        for (uint32_t j = t.first[u]; j < t.first[u + 1]; ++j) d[t.steps[j][0]] = std::min(d[t.steps[j][0]], d[u] + t.steps[j][1]);
    }
    return d;
}
// Filtered (not masked) sub-table: only steps with both ends inside.
CellStepTable filtered(SphereNavigationLod& lod, const SphereCorridor& c, const CellStepTable& t) {
    return bakeCellSteps(t.nodes(), [&](int u, auto&& relax) {
        if (!lod.inside(c, u)) return;
        for (uint32_t j = t.first[size_t(u)]; j < t.first[size_t(u) + 1]; ++j) if (lod.inside(c, int(t.steps[j][0]))) relax(int(t.steps[j][0]), t.steps[j][1]);
    });
}

struct Counts { size_t levels = 0, parents = 0, indexParents = 0, cubeParents = 0, lod = 0, corridorOk = 0, fallbacks = 0, coarseMiss = 0, unreachable = 0,
                optimal = 0, rescued = 0, flows = 0, descents = 0, refreshes = 0, fullCells = 0, recomputed = 0, totalClusters = 0, linkSteps = 0; double ratio = 0; };

void hierarchy(SphereNavigationLod& lod, const std::string& at, Counts& n) {
    SphereNavigation& fine = lod.fine();
    const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&fine.topology());
    for (int l = 1; l < lod.levelCount(); ++l) {
        const SphereNavigation& lo = lod.level(l - 1), &hi = lod.level(l);
        const auto& par = lod.parentMap(l - 1);
        bool ok = par.size() == size_t(lo.cellCount());
        for (int c = 0; c < lo.cellCount() && ok; ++c) ok = par[size_t(c)] == hi.topology().cellFromDir(lo.cellDir(c));
        check(ok, at + " parent == cellFromDir of the lower centre");
        bool nested = true;
        for (int f = 0; f < fine.cellCount(); ++f) nested &= lod.ancestor(f, l) == par[size_t(lod.ancestor(f, l - 1))];
        check(nested, at + " fineToLevel composes the parent maps");
        if (cube && l == 1) {   // informational: how often cellFromDir equals the index parent (face, x / 2, y / 2)
            const auto& cs = cube->cubeSphere();
            const auto& hs = dynamic_cast<const spatial::CubeSphereTopology&>(hi.topology()).cubeSphere();
            for (int c = 0; c < lo.cellCount(); ++c) {
                const auto cc = cs.cell(c);
                n.indexParents += par[size_t(c)] == hs.cellId(cc.face, cc.x / 2, cc.y / 2);
                ++n.cubeParents;
            }
        }
        // aggregate rule
        std::vector<uint32_t> first, cells;
        lod.members(l, first, cells);
        bool agg = true, any = true;
        for (int a = 0; a < hi.cellCount(); ++a) {
            uint32_t open = 0, sum = 0;
            for (uint32_t k = first[size_t(a)]; k < first[size_t(a) + 1]; ++k) { const uint8_t c = fine.cellCost(int(cells[k])); open += c != 0; sum += c; }
            const uint32_t m = first[size_t(a) + 1] - first[size_t(a)];
            uint32_t want = 0;
            if (open) want = std::min<uint32_t>(255, ((sum + open - 1) / open * m + open - 1) / open);
            agg &= hi.cellCost(a) == want;
            any &= (hi.cellCost(a) != 0) == (open != 0);
        }
        check(agg, at + " coarse class == aggregate rule");
        check(any, at + " coarse cell open iff a fine member is open");
        n.parents += par.size();
        ++n.levels;
    }
}

void runTopology(const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Counts& n) {
    Rng r{seed};
    SphereNavigation nav(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 3; ++pass) {
        const std::string at = name + (pass == 1 ? " links" : pass == 2 ? " patchy" : "");
        nav.setCellCosts(pass == 2 ? patchyCosts(r, nav, 5, 10) : randomCosts(r, N, 14));
        nav.setLinks(pass ? randomLinks(r, nav, 14) : GridLinks(uint32_t(N), {}));
        SphereNavigationLod lod(nav, 3);
        hierarchy(lod, at, n);
        // incremental edits through the LOD == fresh sync
        for (int k = 0; k < 60; ++k) lod.setCellCost(int(r.next() % uint32_t(N)), uint8_t(r.next() % 3 == 0 ? 0 : 1 + r.next() % 4));
        if (pass) for (uint32_t k = 0; k < 4; ++k) { const uint32_t li = r.next() % uint32_t(nav.links().linkCount()); lod.setLinkEnabled(li, !nav.links().link(li).enabled); }
        {
            SphereNavigationLod fresh(nav, 3);
            bool same = fresh.levelCount() == lod.levelCount();
            for (int l = 1; same && l < lod.levelCount(); ++l) {
                for (int a = 0; a < lod.level(l).cellCount(); ++a) same &= fresh.level(l).cellCost(a) == lod.level(l).cellCost(a);
                const auto& x = fresh.level(l).links().links(), &y = lod.level(l).links().links();
                same &= x.size() == y.size();
                for (size_t i = 0; same && i < x.size(); ++i) same = x[i].from == y[i].from && x[i].to == y[i].to && x[i].enabled == y[i].enabled;
            }
            check(same, at + " incremental LOD edits == fresh sync");
        }
        // corridor searches
        for (int q = 0; q < 16; ++q) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            const SpherePath full = nav.findPath(s, g);
            for (int level = 1; level < lod.levelCount(); ++level) {
                SphereLodQuery lq; lq.level = level; lq.margin = q % 3;   // margin 0: narrow corridors that often miss
                SphereLodStats st;
                const SpherePath p = lod.findPathLod(s, g, lq, &st);
                uint64_t pc = 0;
                const std::string qa = at + " L" + std::to_string(level) + " " + std::to_string(s) + "->" + std::to_string(g);
                check(legalPath(nav, p, &pc) && !p.cells.empty() && p.cells.front() == s, qa + " legal");
                check(p.reached == full.reached, qa + " reachability == A*");
                if (p.reached) {
                    check(p.cells.back() == g && pc == p.cost && p.cost >= full.cost, qa + " cost >= optimal");
                    n.ratio += full.cost ? double(p.cost) / double(full.cost) : 1.0;
                    n.optimal += p.cost == full.cost;
                    for (uint8_t v : p.viaLink) n.linkSteps += v;
                } else ++n.unreachable;
                n.fallbacks += st.fallback; n.rescued += st.fallback && p.reached; n.coarseMiss += !st.coarseReached; n.corridorOk += st.corridorReached;
                ++n.lod;
                // corridor optimum and the GPU table semantics
                const SphereCorridor c = lod.corridor(level, s, g, lq.margin);
                if (!c.valid) continue;
                const SpherePath cp = lod.findPathInCorridor(c, s, g);
                const auto dr = tableDijkstra(filtered(lod, c, nav.stepTable()), {s});
                check(cp.reached == (dr[size_t(g)] != UINT64_MAX), qa + " corridor reachability == restricted Dijkstra");
                if (cp.reached) check(cp.cost == dr[size_t(g)], qa + " corridor cost == restricted Dijkstra");
                const CellStepTable mt = lod.maskedTable(c, nav.stepTable());
                CellSearchScratch sc;
                const auto h = nav.heuristicTable(g);
                std::vector<int> cells;
                CellAStarQuery aq;
                auto heur = [&](int v) { return h[size_t(v)]; };
                aq.begin(sc, size_t(N), s, g, INT_MAX, heur);
                aq.step(SIZE_MAX, heur, [&](int u, auto&& relax) { for (uint32_t j = mt.first[size_t(u)]; j < mt.first[size_t(u) + 1]; ++j) relax(int(mt.steps[j][0]), mt.steps[j][1]); });
                const bool found = aq.result(cells);
                check(found == cp.reached && cells == cp.cells && aq.settled() == cp.settled, qa + " A* over maskedTable == corridor search");
            }
            // automatic level
            SphereLodStats st;
            const SpherePath pa = lod.findPathLod(s, g, {}, &st);
            check(st.level == lod.pickLevel(s, g) && pa.reached == full.reached, at + " auto level");
        }
        // corridor flow fields
        for (int q = 0; q < 3; ++q) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            const SphereCorridor c = lod.corridor(lod.levelCount() - 1, s, g, 1);
            std::vector<int> goals{g};
            for (int k = 0; k < q; ++k) goals.push_back(openCell(r, nav));
            const SphereFlowField f = lod.flowFieldInCorridor(c, goals);
            const auto d = tableDijkstra(filtered(lod, c, nav.reverseTable()), f.goals);
            bool eq = true;
            for (int v = 0; v < N; ++v) eq &= (d[size_t(v)] == UINT64_MAX ? SphereFlowField::kUnreachable : uint32_t(d[size_t(v)])) == f.value[size_t(v)];
            check(eq, at + " corridor flow == restricted Dijkstra");
            const CellStepTable& t = nav.stepTable();
            for (int v = 0; v < N; ++v) {
                if (f.value[size_t(v)] == SphereFlowField::kUnreachable || !f.value[size_t(v)]) continue;
                std::vector<int> walk{v};
                uint64_t cost = 0;
                for (int k = 0; k < N; ++k) {
                    const uint32_t j = lod.flowStepInCorridor(c, f, walk.back());
                    if (j == kSphereNavNone) break;
                    cost += t.steps[j][1]; walk.push_back(int(t.steps[j][0]));
                }
                SpherePath pp; pp.cells = walk;
                check(legalPath(nav, pp, nullptr) && std::find(f.goals.begin(), f.goals.end(), walk.back()) != f.goals.end() && cost == f.value[size_t(v)],
                      at + " corridor descent reaches a goal at the field cost");
                for (int w : walk) check(lod.inside(c, w), at + " corridor descent stays inside");
                ++n.descents;
            }
            ++n.flows;
        }
    }
}

// Incremental HPA* refresh == full rebuild.
bool sameGraph(const CellClusterHpaGraph& a, const CellClusterHpaGraph& b) {
    return a.trans == b.trans && a.nodes == b.nodes && a.partners == b.partners && a.dist == b.dist;
}
void incrementalHpa(const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Counts& n) {
    Rng r{seed};
    SphereNavigation nav(topo), ref(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 2; ++pass) {
        const std::string at = name + (pass ? " links" : "") + " incremental HPA*";
        nav.setCellCosts(randomCosts(r, N, 18));
        nav.setLinks(pass ? randomLinks(r, nav, 20) : GridLinks(uint32_t(N), {}));
        nav.buildHpa(name == "cube" ? 6 : 4);
        nav.hpaGraph();
        check(nav.lastHpaRefresh().full, at + " first build is full");
        for (int round = 0; round < 40; ++round) {
            const int edits = 1 + int(r.next() % (round % 5 == 4 ? 12 : 3));
            for (int k = 0; k < edits; ++k) {
                if (pass && r.next() % 4 == 0) { const uint32_t li = r.next() % uint32_t(nav.links().linkCount()); nav.setLinkEnabled(li, !nav.links().link(li).enabled); }
                else {
                    int c = int(r.next() % uint32_t(N));
                    // half of the edits on entrance cells (border runs split / merge)
                    const auto& G = nav.hpaGraph();
                    if (round % 2 == 0) { const auto& nd = G.nodes[r.next() % G.nodes.size()]; if (!nd.empty()) c = nd[r.next() % nd.size()]; }
                    nav.setCellCost(c, uint8_t(nav.cellCost(c) ? (r.next() % 3 == 0 ? 0 : 1 + r.next() % 4) : 1));
                }
            }
            const CellClusterHpaGraph inc = nav.hpaGraph();
            const SphereHpaRefresh rf = nav.lastHpaRefresh();
            std::vector<uint8_t> costs(static_cast<size_t>(N));
            for (int c = 0; c < N; ++c) costs[size_t(c)] = nav.cellCost(c);
            ref.setCellCosts(costs);
            ref.setLinks(nav.links());
            ref.buildHpa(name == "cube" ? 6 : 4);
            check(sameGraph(inc, ref.hpaGraph()), at + " round " + std::to_string(round) + " graph == full rebuild");
            n.fullCells += rf.full;
            n.recomputed += rf.costClusters; n.totalClusters += nav.hpaTopology().clusters.size();
            for (int q = 0; q < 3; ++q) {
                const int s = openCell(r, nav), g = openCell(r, nav);
                const SpherePath a = nav.findPathHpa(s, g), b = ref.findPathHpa(s, g);
                check(a.cells == b.cells && a.cost == b.cost && a.reached == b.reached, at + " query == full rebuild");
            }
            ++n.refreshes;
        }
    }
}

void bigPlanets() {
    for (int kind = 0; kind < 2; ++kind) {
        std::unique_ptr<spatial::SphereCellTopology> topo;
        if (kind == 0) topo = std::make_unique<spatial::CubeSphereTopology>(96);
        else topo = std::make_unique<spatial::GeodesicSphere>(80);
        Rng r{4242u + uint32_t(kind)};
        SphereNavigation nav(*topo);
        nav.setCellCosts(patchyCosts(r, nav, 40, 10));
        nav.prepare();
        auto t0 = std::chrono::steady_clock::now();
        nav.buildHpa(16);
        nav.hpaGraph();
        const double tHpa = msSince(t0);
        t0 = std::chrono::steady_clock::now();
        SphereNavigationLod lod(nav, 4);
        const double tLod = msSince(t0);
        struct Acc { double ms = 0; uint64_t settled = 0, cost = 0; size_t fb = 0; };
        Acc A, H, L2, LA, Lv[5];
        int q = 0, far = 0;
        for (int k = 0; k < 24; ++k) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            t0 = std::chrono::steady_clock::now();
            const SpherePath p = nav.findPath(s, g);
            A.ms += msSince(t0);
            t0 = std::chrono::steady_clock::now();
            SphereHpaStats hs;
            const SpherePath h = nav.findPathHpa(s, g, &hs);
            H.ms += msSince(t0);
            auto lodRun = [&](Acc& acc, int level, int margin) {
                SphereLodQuery lq; lq.level = level; lq.margin = margin;
                SphereLodStats st;
                const auto t1 = std::chrono::steady_clock::now();
                const SpherePath lp = lod.findPathLod(s, g, lq, &st);
                acc.ms += msSince(t1);
                check(lp.reached == p.reached && (!p.reached || lp.cost >= p.cost), "big LOD reachability / cost");
                acc.settled += st.settled(); acc.cost += lp.reached ? lp.cost : 0; acc.fb += st.fallback;
                return st.level;
            };
            if (!p.reached) continue;
            lodRun(L2, 2, 2);
            for (int l = 1; l < lod.levelCount(); ++l) lodRun(Lv[l], l, 1);
            far += lodRun(LA, -1, 1) > 0;
            A.settled += p.settled; A.cost += p.cost;
            H.settled += hs.abstractSettled + hs.refineSettled; H.cost += h.cost;
            ++q;
        }
        auto row = [&](const char* what, const Acc& a) {
            std::printf("  %-26s %7.2f ms  %7llu settled  cost x%.3f  fallbacks %zu\n", what, a.ms / 24, (unsigned long long)(a.settled / uint64_t(std::max(q, 1))),
                        A.cost ? double(a.cost) / double(A.cost) : 1.0, a.fb);
        };
        std::printf("big %s: %d cells, %d LOD levels (cells", kind ? "geodesic(80)" : "cube(96)", nav.cellCount(), lod.levelCount());
        for (int l = 0; l < lod.levelCount(); ++l) std::printf(" %d", lod.level(l).cellCount());
        std::printf("), LOD build %.1f ms; %d reached queries (%d auto-picked a coarse level)\n", tLod, q, far);
        row("A*", A); row("HPA* (span 16)", H); for (int l = 1; l < lod.levelCount(); ++l) row(("LOD level " + std::to_string(l) + ", margin 1").c_str(), Lv[l]);
        row("LOD level 2, margin 2", L2); row("LOD auto level, margin 1", LA);
        // incremental HPA* refresh vs full rebuild after one edit
        double tInc = 0;
        size_t rec = 0;
        nav.setCellCost(openCell(r, nav), 0);   // first incremental refresh also builds the step-influence index
        nav.hpaGraph();
        for (int k = 0; k < 20; ++k) {
            const int c = openCell(r, nav);
            nav.setCellCost(c, 0);
            nav.prepare();
            t0 = std::chrono::steady_clock::now();
            nav.hpaGraph();
            tInc += msSince(t0);
            rec += nav.lastHpaRefresh().costClusters;
            check(!nav.lastHpaRefresh().full, "big refresh incremental");
        }
        nav.invalidateHpa();
        t0 = std::chrono::steady_clock::now();
        nav.hpaGraph();
        const double tFull = msSince(t0);
        std::printf("  HPA* graph: build %.1f ms, full rebuild %.1f ms, incremental refresh after one blocked cell %.2f ms (%.1f of %zu clusters recomputed)\n",
                    tHpa, tFull, tInc / 20, double(rec) / 20, nav.hpaTopology().clusters.size());
    }
}
} // namespace

int main() {
    Counts n;
    spatial::CubeSphereTopology cube(16);
    spatial::GeodesicSphere geo(16);
    const auto t0 = std::chrono::steady_clock::now();
    runTopology(cube, "cube", 11, n);
    runTopology(geo, "geodesic", 22, n);
    std::printf("LOD hierarchy: %zu levels, %zu parent cells == cellFromDir, nested, aggregate rule holds; cube parents == index parent %zu / %zu\n",
                n.levels, n.parents, n.indexParents, n.cubeParents);
    std::printf("LOD corridor: %zu searches legal, reachability == A* (%zu unreachable), %zu corridor hits, %zu fallbacks (%zu coarse misses, %zu reached the goal only through the fallback), %zu optimal, mean cost x%.3f, %zu link steps;"
                " corridor cost == restricted Dijkstra, masked-table A* identical\n",
                n.lod, n.unreachable, n.corridorOk, n.fallbacks, n.coarseMiss, n.rescued, n.optimal, n.lod - n.unreachable ? n.ratio / double(n.lod - n.unreachable) : 0.0, n.linkSteps);
    std::printf("corridor flow: %zu fields == restricted Dijkstra, %zu descents reach a goal inside the corridor (%.0f ms)\n", n.flows, n.descents, msSince(t0));
    spatial::CubeSphereTopology cube2(18);
    spatial::GeodesicSphere geo2(14);
    incrementalHpa(cube2, "cube", 33, n);
    incrementalHpa(geo2, "geodesic", 44, n);
    std::printf("incremental HPA*: %zu refreshes == full rebuild (graph and queries), %zu fell back to full, intra costs recomputed for %zu of %zu cluster visits\n",
                n.refreshes, n.fullCells, n.recomputed, n.totalClusters);
    bigPlanets();
    if (failures) { std::printf("nav_sphere_lod: %d FAILURES\n", failures); return 1; }
    std::printf("nav_sphere_lod: PASS\n");
    return 0;
}
