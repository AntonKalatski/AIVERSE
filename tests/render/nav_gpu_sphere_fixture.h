#pragma once
#include "nav_gpu_cells_fixture.h"
#include "engine/nav/GpuSphereNavigation.h"

// Planet navigation GPU twins (NAV stage 3e) on the cube-sphere and the geodesic grid, with and without off-mesh
// links: A* (full and budgeted), multi-goal flow fields and their descent, HPA* (intra-cluster costs, abstract route,
// refined path) and the great-circle line walks / smoothing must equal SphereNavigation bit for bit.
namespace aiverse::nav::test {

namespace sphere_fixture {
using cells_detail::Run;
using cells_detail::heapFor;
using cells_detail::search;

inline std::vector<uint8_t> costs(Rng& r, int n, uint32_t blockedPct) {
    std::vector<uint8_t> c(static_cast<size_t>(n));
    for (auto& x : c) { const uint32_t k = r.next() % 100; x = k < blockedPct ? 0 : uint8_t(1 + (k % 5 == 0 ? r.next() % 4 : 0)); }
    return c;
}
inline int openCell(Rng& r, SphereNavigation& nav) { for (;;) { const int c = int(r.next() % uint32_t(nav.cellCount())); if (nav.open(c)) return c; } }
inline GridLinks links(Rng& r, SphereNavigation& nav, int count) {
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
struct Counts { size_t astar = 0, partial = 0, flows = 0, descents = 0, hpa = 0, lines = 0, clear = 0, smooth = 0; };

// Line walks of (a, b) pairs on the GPU: samples, SPATIUM cellFromDir, walk.
inline std::vector<std::array<uint32_t, 4>> gpuLines(gfx::Device& d, GpuSphereLines& gl, SphereNavigation& nav, const std::vector<std::pair<int, int>>& qs) {
    Buffers b(d);
    std::vector<std::array<uint32_t, 4>> qw;
    for (auto [x, y] : qs) qw.push_back({uint32_t(x), uint32_t(y), 0u, 0u});
    const auto centres = packGpuSphereCentres(nav);
    const auto cb = b.upload(centres), qb = b.upload(qw), rb = b.make(qs.size() * 16);
    GpuCellData surf; surf.add(nav.surfaceTable());
    const auto sb = b.upload(surf.words);
    const GpuSphereLineParams p = gpuSphereLineParams(nav, uint32_t(qs.size()));
    if (const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&nav.topology())) {
        const auto wb = b.upload(spatial::packGpuCubeSphereWarp(cube->cubeSphere()));
        submit(d, [&] { return gl.encodeCube(d, cb, qb, sb, wb, rb, p); });
    } else {
        const auto& geo = dynamic_cast<const spatial::GeodesicSphere&>(nav.topology());
        const auto pk = spatial::packGpuGeodesicSphere(geo);
        require(pk.centres == centres, "geodesic centres == navigation centres", d);
        const auto fb = b.upload(pk.faces), firstb = b.upload(pk.first), adjb = b.upload(pk.adj);
        submit(d, [&] { return gl.encodeGeodesic(d, cb, qb, sb, fb, firstb, adjb, rb, p); });
    }
    return b.read<std::array<uint32_t, 4>>(rb, qs.size());
}

inline void runTopology(gfx::Device& d, GpuCellSearch& gs, GpuSphereLines& gl,
                        const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Counts& n) {
    Rng r(seed);
    SphereNavigation nav(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 2; ++pass) {
        const std::string at = "sphere " + name + (pass ? " links" : "");
        nav.setCellCosts(costs(r, N, pass ? 30 : 15));
        nav.setLinks(pass ? links(r, nav, 16) : GridLinks(uint32_t(N), {}));
        nav.buildHpa(name == "cube" ? 8 : 4);
        const CellStepTable& table = nav.stepTable();
        // ---- A* (full and budgeted)
        {
            struct Q { int s, g; uint32_t budget; };
            std::vector<Q> qs;
            for (int k = 0; k < 20; ++k) qs.push_back({openCell(r, nav), openCell(r, nav), k % 5 == 2 ? 10 + r.next() % 80 : 0xffffffffu});
            GpuCellData data;
            const uint32_t at0 = data.add(table);
            std::vector<GpuCellQuery> gq;
            for (const auto& q : qs) gq.push_back(gpuSpherePathQuery(data, at0, uint32_t(N), nav.heuristicTable(q.g), q.s, q.g, q.budget));
            const Run run = search(d, gs, data, gq, heapFor(table));
            for (size_t i = 0; i < qs.size(); ++i) {
                const SpherePath p = nav.findPath(qs[i].s, qs[i].g, qs[i].budget == 0xffffffffu ? INT_MAX : int(qs[i].budget));
                const std::string qa = at + " A* " + std::to_string(i);
                require(run.res[i][0] == (p.reached ? 1u : 0u) && run.res[i][1] == p.settled, qa + " found / settled", d);
                require(run.cells(i) == p.cells, qa + " path", d);
                require(run.g(i, uint32_t(p.cells.back())) == p.cost, qa + " cost", d);
                ++n.astar; n.partial += !p.reached;
            }
        }
        // ---- flow fields and descent
        {
            std::vector<std::vector<int>> goals;
            for (int k = 0; k < 3; ++k) { goals.push_back({}); for (int j = 0; j <= k * 2; ++j) goals.back().push_back(openCell(r, nav)); }
            GpuCellData data;
            const uint32_t at0 = data.add(nav.reverseTable());
            std::vector<GpuCellQuery> gq;
            std::vector<SphereFlowField> fields;
            for (const auto& g : goals) { fields.push_back(nav.flowField(g)); gq.push_back(gpuSphereSeedQuery(data, at0, uint32_t(N), fields.back().goals)); }
            const Run run = search(d, gs, data, gq, heapFor(nav.reverseTable()));
            GpuCellData desc; desc.add(table);
            for (size_t k = 0; k < fields.size(); ++k) {
                for (int v = 0; v < N; ++v) require(run.g(k, uint32_t(v)) == fields[k].value[size_t(v)], at + " flow value", d);
                Buffers b(d);
                const auto tb = b.upload(desc.words), vb = b.upload(fields[k].value), ob = b.make(size_t(N) * 4);
                GpuCellParams p; p.info = {uint32_t(N), 0, 0, 0}; p.extra = {0, 0, 0, 0};
                submit(d, [&] { return gs.encodeDescent(d, tb, vb, ob, p); });
                const auto out = b.read<uint32_t>(ob, size_t(N));
                for (int v = 0; v < N; ++v) require(out[size_t(v)] == nav.flowStep(fields[k], v), at + " descent " + std::to_string(v), d);
                ++n.flows; n.descents += size_t(N);
            }
        }
        // ---- HPA*: intra-cluster costs, abstract route, refinement
        for (int k = 0; k < 8; ++k) {
            int s = openCell(r, nav), g = openCell(r, nav);
            while (nav.clusterOf(s) == nav.clusterOf(g)) g = openCell(r, nav);
            const SphereHpaPlan pl = nav.planHpa(s, g);
            const std::string qa = at + " HPA* " + std::to_string(k);
            {
                GpuCellData data;
                const CellStepTable fs = nav.clusterTable(pl.startCluster, false), ts = nav.clusterTable(pl.goalCluster, true);
                const uint32_t a0 = data.add(fs), a1 = data.add(ts);
                std::vector<GpuCellQuery> gq{gpuSphereSeedQuery(data, a0, uint32_t(N), {s}), gpuSphereSeedQuery(data, a1, uint32_t(N), {g})};
                const Run run = search(d, gs, data, gq, std::max(heapFor(fs), heapFor(ts)));
                const auto& G = nav.hpaGraph();
                for (size_t e = 0; e < pl.fromS.size(); ++e) require(run.g(0, uint32_t(G.nodes[size_t(pl.startCluster)][e])) == pl.fromS[e], qa + " fromS", d);
                for (size_t e = 0; e < pl.toT.size(); ++e) require(run.g(1, uint32_t(G.nodes[size_t(pl.goalCluster)][e])) == pl.toT[e], qa + " toT", d);
            }
            {
                GpuCellData data;
                const uint32_t a0 = data.add(pl.route.table);
                GpuCellQuery q;
                q.first = a0; q.nodes = pl.route.table.nodes(); q.start = pl.route.start; q.goal = pl.route.goal;
                q.heuristic = uint32_t(GpuCellHeuristic::Table); q.heurArg = data.add(pl.route.heur);
                const Run run = search(d, gs, data, {q}, heapFor(pl.route.table));
                require(run.res[0][0] == (pl.found ? 1u : 0u) && run.res[0][1] == pl.settled, qa + " route found / settled", d);
                std::vector<int> way;
                if (pl.found) for (int id : run.cells(0)) way.push_back(pl.route.cellOf[size_t(id)]);
                require(way == pl.way, qa + " route", d);
            }
            const SpherePath hp = nav.findPathHpa(s, g);
            if (pl.found) {   // refinement: one A* query per intra-cluster stretch
                GpuCellData data;
                const uint32_t a0 = data.add(table);
                std::vector<GpuCellQuery> gq;
                for (size_t i = 0; i + 1 < pl.way.size(); ++i) {
                    const int a = pl.way[i], b = pl.way[i + 1];
                    if (a != b && nav.clusterOf(a) == nav.clusterOf(b)) gq.push_back(gpuSpherePathQuery(data, a0, uint32_t(N), nav.heuristicTable(b), a, b));
                }
                std::vector<int> cells{s};
                if (!gq.empty()) {
                    const Run run = search(d, gs, data, gq, heapFor(table));
                    size_t qi = 0;
                    for (size_t i = 0; i + 1 < pl.way.size(); ++i) {
                        const int a = pl.way[i], b = pl.way[i + 1];
                        if (a == b) continue;
                        if (nav.clusterOf(a) != nav.clusterOf(b)) { cells.push_back(b); continue; }
                        const auto seg = run.cells(qi++);
                        cells.insert(cells.end(), seg.begin() + 1, seg.end());
                    }
                } else for (size_t i = 1; i < pl.way.size(); ++i) if (pl.way[i] != pl.way[i - 1]) cells.push_back(pl.way[i]);
                require(cells == hp.cells, qa + " refined path", d);
            }
            ++n.hpa;
        }
        // ---- great-circle line walks and smoothing
        {
            std::vector<SpherePath> paths;
            for (int k = 0; k < 6; ++k) { const SpherePath p = nav.findPath(openCell(r, nav), openCell(r, nav)); if (p.reached && p.cells.size() > 2) paths.push_back(p); }
            const size_t window = 24;
            std::vector<std::pair<int, int>> qs;
            std::vector<std::array<size_t, 3>> who;   // (path, i, j)
            for (size_t pi = 0; pi < paths.size(); ++pi)
                for (size_t i = 0; i < paths[pi].cells.size(); ++i)
                    for (size_t j = i + 2; j < paths[pi].cells.size() && j <= i + window; ++j) { qs.push_back({paths[pi].cells[i], paths[pi].cells[j]}); who.push_back({pi, i, j}); }
            for (int k = 0; k < 64; ++k) qs.push_back({openCell(r, nav), openCell(r, nav)});   // long arcs across the planet
            const auto res = gpuLines(d, gl, nav, qs);
            for (size_t q = 0; q < qs.size(); ++q) {
                const SphereLine l = nav.lineWalk(qs[q].first, qs[q].second);
                const std::array<uint32_t, 4> want{l.clear ? 1u : 0u, uint32_t(l.stop), l.cost, l.entered};
                require(res[q] == want, at + " line " + std::to_string(q), d);
                n.clear += l.clear;
            }
            n.lines += qs.size();
            // smoothing from the GPU visibility == smoothPath
            for (size_t pi = 0; pi < paths.size(); ++pi) {
                const SpherePath& p = paths[pi];
                const auto prefix = nav.pathPrefix(p);
                auto visible = [&](size_t i, size_t j) {
                    if (j == i + 1) return nav.shortcutVisible(p, prefix, i, j);
                    for (size_t k = i + 1; k <= j; ++k) if (p.viaLink[k]) return false;
                    for (size_t q = 0; q < who.size(); ++q)
                        if (who[q][0] == pi && who[q][1] == i && who[q][2] == j) return res[q][0] == 1u && uint64_t(res[q][2]) <= prefix[j] - prefix[i];
                    return false;
                };
                const auto kept = stringPullIndices(p.cells.size(), window, visible);
                const SphereRoute g = nav.routeFromKept(p, prefix, kept), c = nav.smoothPath(p, window);
                require(g.vertices == c.vertices && g.cells == c.cells && g.cost == c.cost, at + " smoothing " + std::to_string(pi), d);
                ++n.smooth;
            }
        }
    }
}
} // namespace sphere_fixture

inline void runSphere(gfx::Device& d) {
    using namespace sphere_fixture;
    if (!GpuCellSearch::supported(d) || !GpuSphereLines::supported(d)) {
        std::cout << "NAV GPU sphere SKIP\n";
        return;
    }
    GpuCellSearch gs;
    GpuSphereLines gl;
    require(gs.initialize(d) && gl.initialize(d), "compile sphere kernels", d);
    Counts n;
    {
        spatial::CubeSphereTopology cube(10);
        spatial::GeodesicSphere geo(9);
        runTopology(d, gs, gl, cube, "cube", 9300, n);
        runTopology(d, gs, gl, geo, "geodesic", 9400, n);
    }
    gs.shutdown(d); gl.shutdown(d);
    std::cout << "NAV GPU sphere PASS: A* " << n.astar << " (" << n.partial << " partial), flow fields " << n.flows << " (" << n.descents
              << " descents), HPA* " << n.hpa << " (costs, routes, refined paths), line walks " << n.lines << " (" << n.clear << " clear), smoothing "
              << n.smooth << " identical\n";
}

} // namespace aiverse::nav::test
