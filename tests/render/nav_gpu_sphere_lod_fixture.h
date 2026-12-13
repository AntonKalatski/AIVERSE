#pragma once
#include "nav_gpu_sphere_fixture.h"
#include "engine/nav/GpuSphereNavigationLod.h"
#include "engine/spatial/GpuCubeSphere.h"
#include "engine/spatial/GpuGeodesicSphere.h"

// Level-of-detail planet search and incremental sphere HPA* GPU twins (NAV planet polish 4.1.0) on the cube-sphere and
// the geodesic grid, with and without off-mesh links: parent maps (SPATIUM cellFromDir of the lower level's
// centres), coarse cost classes, coarse routes, corridor dilation, masked step tables, corridor A*, corridor flow
// fields and descent, and the intra-cluster costs of an incrementally refreshed HPA* graph must equal
// SphereNavigationLod / SphereNavigation bit for bit.
namespace aiverse::nav::test {

namespace sphere_lod_fixture {
using cells_detail::Run;
using cells_detail::heapFor;
using cells_detail::search;
using sphere_fixture::costs;
using sphere_fixture::links;
using sphere_fixture::openCell;
struct Counts { size_t parents = 0, classes = 0, routes = 0, rings = 0, masks = 0, corridor = 0, flows = 0, descents = 0, hpaRows = 0; };

struct Kernels { GpuCellSearch& gs; GpuSphereLod& lod; spatial::GpuCubeSphere& cube; spatial::GpuGeodesicSphere& geo; };

// Cell ids of the level-(l + 1) topology for every level-l centre, on the GPU.
inline std::vector<int32_t> gpuParents(gfx::Device& d, Kernels& k, const SphereNavigation& lower, const SphereNavigation& upper) {
    std::vector<std::array<uint32_t, 4>> dirs;
    for (int c = 0; c < lower.cellCount(); ++c) { const auto pk = spatial::packGpuCubeSphereDir(lower.cellDir(c)); dirs.push_back(pk[0]); dirs.push_back(pk[1]); }
    const size_t n = size_t(lower.cellCount());
    Buffers b(d);
    const auto db = b.upload(dirs), ob = b.make(n * 4);
    if (const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&upper.topology())) {
        const auto wb = b.upload(spatial::packGpuCubeSphereWarp(cube->cubeSphere()));
        spatial::GpuCubeSphereParams p{}; p.info = {uint32_t(n), uint32_t(cube->cubeSphere().faceSize()), 0, 0};
        submit(d, [&] { return k.cube.cellFromDir(d, db, wb, ob, p); });
    } else {
        const auto pk = spatial::packGpuGeodesicSphere(dynamic_cast<const spatial::GeodesicSphere&>(upper.topology()));
        const auto cb = b.upload(pk.centres), fb = b.upload(pk.faces), firstb = b.upload(pk.first), ab = b.upload(pk.adj);
        spatial::GpuGeodesicSphereParams p{}; p.info = {uint32_t(n), uint32_t(upper.cellCount()), 0, 0};
        submit(d, [&] { return k.geo.cellFromDir(d, db, cb, fb, firstb, ab, ob, p); });
    }
    const auto out = b.read<uint32_t>(ob, n);
    return std::vector<int32_t>(out.begin(), out.end());
}
// Masked table words of a fine table (packed at word 0) on the GPU.
inline std::vector<uint32_t> gpuMasked(gfx::Device& d, Kernels& k, const SphereNavigationLod& lod, const SphereCorridor& c, const CellStepTable& t) {
    GpuCellData data; data.add(t);
    std::vector<uint32_t> anc(lod.fineToLevel(c.level).begin(), lod.fineToLevel(c.level).end());
    std::vector<uint32_t> mask(c.coarse.begin(), c.coarse.end());
    Buffers b(d);
    const auto tb = b.upload(data.words), ab = b.upload(anc), mb = b.upload(mask), ob = b.make(data.words.size() * 4);
    GpuSphereLodParams p; p.info = {t.nodes(), 0, 0, 0};
    submit(d, [&] { return k.lod.encodeMask(d, tb, ab, mb, ob, p); });
    return b.read<uint32_t>(ob, data.words.size());
}

inline void runTopology(gfx::Device& d, Kernels& k, const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Counts& n) {
    Rng r(seed);
    SphereNavigation nav(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 2; ++pass) {
        const std::string at = "sphere LOD " + name + (pass ? " links" : "");
        nav.setCellCosts(costs(r, N, pass ? 25 : 12));
        nav.setLinks(pass ? links(r, nav, 14) : GridLinks(uint32_t(N), {}));
        SphereNavigationLod lod(nav, 3);
        require(lod.levelCount() >= 3, at + " levels", d);
        // ---- parent maps and coarse classes
        std::vector<uint32_t> fineCost(static_cast<size_t>(N));
        for (int c = 0; c < N; ++c) fineCost[size_t(c)] = nav.cellCost(c);
        for (int l = 1; l < lod.levelCount(); ++l) {
            require(gpuParents(d, k, lod.level(l - 1), lod.level(l)) == lod.parentMap(l - 1), at + " parent map " + std::to_string(l), d);
            n.parents += size_t(lod.level(l - 1).cellCount());
            const uint32_t nc = uint32_t(lod.level(l).cellCount());
            Buffers b(d);
            const auto mb = b.upload(packGpuSphereMembers(lod, l)), fb = b.upload(fineCost), ob = b.make(size_t(nc) * 4);
            GpuSphereLodParams p; p.info = {nc, 0, 0, 0};
            submit(d, [&] { return k.lod.encodeAggregate(d, mb, fb, ob, p); });
            const auto out = b.read<uint32_t>(ob, nc);
            for (uint32_t a = 0; a < nc; ++a) require(out[a] == lod.level(l).cellCost(int(a)), at + " coarse class " + std::to_string(l), d);
            n.classes += nc;
        }
        // ---- corridor queries: coarse route, dilation, masked table, corridor A*
        for (int level = 1; level < lod.levelCount(); ++level) {
            SphereNavigation& coarse = lod.level(level);
            struct Q { int s, g, margin; };
            std::vector<Q> qs;
            for (int q = 0; q < 4; ++q) qs.push_back({openCell(r, nav), openCell(r, nav), 1 + q % 2});
            // coarse routes, one batch
            GpuCellData cd;
            const uint32_t c0 = cd.add(coarse.stepTable());
            std::vector<GpuCellQuery> cq;
            for (const auto& q : qs) {
                const int cs = lod.ancestor(q.s, level), cg = lod.ancestor(q.g, level);
                cq.push_back(gpuSpherePathQuery(cd, c0, uint32_t(coarse.cellCount()), coarse.heuristicTable(cg), cs, cg));
            }
            const Run cr = search(d, k.gs, cd, cq, heapFor(coarse.stepTable()));
            std::vector<SphereCorridor> cors;
            for (size_t i = 0; i < qs.size(); ++i) {
                const std::string qa = at + " L" + std::to_string(level) + " query " + std::to_string(i);
                SphereCorridor c = lod.corridor(level, qs[i].s, qs[i].g, qs[i].margin);
                require(cr.res[i][0] == (c.valid ? 1u : 0u) && cr.res[i][1] == c.coarseSettled && cr.cells(i) == c.route, qa + " coarse route", d);
                ++n.routes;
                // dilation, one dispatch per ring
                std::vector<uint32_t> m(size_t(coarse.cellCount()), 0);
                for (int cell : cr.cells(i)) m[size_t(cell)] = 1;
                Buffers b(d);
                const auto nb = b.upload(packGpuSphereNeighbours(coarse));
                GpuSphereLodParams p; p.info = {uint32_t(coarse.cellCount()), 0, 0, 0};
                for (int ring = 0; ring < qs[i].margin; ++ring) {
                    const auto ib = b.upload(m), ob = b.make(m.size() * 4);
                    submit(d, [&] { return k.lod.encodeDilate(d, nb, ib, ob, p); });
                    m = b.read<uint32_t>(ob, m.size());
                    ++n.rings;
                }
                require(std::vector<uint8_t>(m.begin(), m.end()) == c.coarse, qa + " corridor mask", d);
                // masked step table
                const CellStepTable mt = lod.maskedTable(c, nav.stepTable());
                GpuCellData want; want.add(mt);
                require(gpuMasked(d, k, lod, c, nav.stepTable()) == want.words, qa + " masked table", d);
                ++n.masks;
                cors.push_back(std::move(c));
            }
            // corridor A* over the masked tables, one batch
            GpuCellData fd;
            std::vector<GpuCellQuery> fq;
            std::vector<size_t> who;
            uint32_t heap = 64;
            for (size_t i = 0; i < qs.size(); ++i) {
                if (!cors[i].valid) continue;
                const CellStepTable mt = lod.maskedTable(cors[i], nav.stepTable());
                const uint32_t a0 = fd.add(mt);
                fq.push_back(gpuSpherePathQuery(fd, a0, uint32_t(N), nav.heuristicTable(qs[i].g), qs[i].s, qs[i].g, i == 3 ? 40u : 0xffffffffu));
                who.push_back(i);
                heap = std::max(heap, heapFor(mt));
            }
            if (fq.empty()) continue;
            const Run fr = search(d, k.gs, fd, fq, heap);
            for (size_t j = 0; j < who.size(); ++j) {
                const size_t i = who[j];
                const SpherePath p = lod.findPathInCorridor(cors[i], qs[i].s, qs[i].g, i == 3 ? 40 : INT_MAX);
                const std::string qa = at + " L" + std::to_string(level) + " corridor A* " + std::to_string(i);
                require(fr.res[j][0] == (p.reached ? 1u : 0u) && fr.res[j][1] == p.settled, qa + " found / settled", d);
                require(fr.cells(j) == p.cells && fr.g(j, uint32_t(p.cells.back())) == p.cost, qa + " path / cost", d);
                ++n.corridor;
            }
        }
        // ---- corridor flow fields and descent
        for (int q = 0; q < 2; ++q) {
            const int s = openCell(r, nav), g = openCell(r, nav);
            const SphereCorridor c = lod.corridor(2, s, g, 1);
            std::vector<int> goals{g};
            if (q) goals.push_back(openCell(r, nav));
            const SphereFlowField f = lod.flowFieldInCorridor(c, goals);
            const CellStepTable mr = lod.maskedTable(c, nav.reverseTable()), mf = lod.maskedTable(c, nav.stepTable());
            GpuCellData want; want.add(mr);
            require(gpuMasked(d, k, lod, c, nav.reverseTable()) == want.words, at + " masked reverse table", d);
            GpuCellData fd;
            const uint32_t a0 = fd.add(mr);
            const Run run = search(d, k.gs, fd, {gpuSphereSeedQuery(fd, a0, uint32_t(N), f.goals)}, heapFor(mr));
            for (int v = 0; v < N; ++v) require(run.g(0, uint32_t(v)) == f.value[size_t(v)], at + " corridor flow value", d);
            GpuCellData desc; desc.add(mf);
            Buffers b(d);
            const auto tb = b.upload(desc.words), vb = b.upload(f.value), ob = b.make(size_t(N) * 4);
            GpuCellParams p; p.info = {uint32_t(N), 0, 0, 0}; p.extra = {0, 0, 0, 0};
            submit(d, [&] { return k.gs.encodeDescent(d, tb, vb, ob, p); });
            const auto out = b.read<uint32_t>(ob, size_t(N));
            for (int v = 0; v < N; ++v) require(out[size_t(v)] == lod.flowStepInCorridor(c, f, v), at + " corridor descent " + std::to_string(v), d);
            ++n.flows; n.descents += size_t(N);
        }
        // ---- incremental HPA*: intra-cluster costs of the clusters around edited cells after a refresh
        nav.buildHpa(name == "cube" ? 6 : 4);
        nav.hpaGraph();
        for (int round = 0; round < 3; ++round) {
            std::vector<int> edited;
            for (int e = 0; e < 4; ++e) { const int c = int(r.next() % uint32_t(N)); edited.push_back(c); nav.setCellCost(c, uint8_t(nav.cellCost(c) ? 0 : 2)); }
            if (pass) { const uint32_t li = r.next() % uint32_t(nav.links().linkCount()); nav.setLinkEnabled(li, !nav.links().link(li).enabled); }
            const CellClusterHpaGraph& G = nav.hpaGraph();
            require(!nav.lastHpaRefresh().full, at + " refresh incremental", d);
            for (int c : edited) {
                const int cl = nav.clusterOf(c);
                const auto& nodes = G.nodes[size_t(cl)];
                if (nodes.empty()) continue;
                GpuCellData data;
                const CellStepTable t = nav.clusterTable(cl, false);
                const uint32_t a0 = data.add(t);
                std::vector<GpuCellQuery> gq;
                for (int32_t nd : nodes) gq.push_back(gpuSphereSeedQuery(data, a0, uint32_t(N), {int(nd)}));
                const Run run = search(d, k.gs, data, gq, heapFor(t));
                const size_t kk = nodes.size();
                for (size_t i = 0; i < kk; ++i)
                    for (size_t j = 0; j < kk; ++j) require(run.g(i, uint32_t(nodes[j])) == G.dist[size_t(cl)][i * kk + j], at + " refreshed intra cost", d);
                n.hpaRows += kk;
            }
        }
    }
}
} // namespace sphere_lod_fixture

inline void runSphereLod(gfx::Device& d) {
    using namespace sphere_lod_fixture;
    if (!GpuCellSearch::supported(d) || !GpuSphereLod::supported(d) || !spatial::GpuCubeSphere::supported(d) || !spatial::GpuGeodesicSphere::supported(d)) {
        std::cout << "NAV GPU sphere LOD SKIP\n";
        return;
    }
    GpuCellSearch gs;
    GpuSphereLod gl;
    spatial::GpuCubeSphere gc;
    spatial::GpuGeodesicSphere gg;
    require(gs.initialize(d) && gl.initialize(d) && gc.initialize(d) && gg.initialize(d), "compile sphere LOD kernels", d);
    Kernels k{gs, gl, gc, gg};
    Counts n;
    {
        spatial::CubeSphereTopology cube(12);
        spatial::GeodesicSphere geo(12);
        runTopology(d, k, cube, "cube", 9500, n);
        runTopology(d, k, geo, "geodesic", 9600, n);
    }
    gs.shutdown(d); gl.shutdown(d); gc.shutdown(d); gg.shutdown(d);
    std::cout << "NAV GPU sphere LOD PASS: parent maps " << n.parents << " cells, coarse classes " << n.classes << ", coarse routes " << n.routes
              << ", dilation rings " << n.rings << ", masked tables " << n.masks << ", corridor A* " << n.corridor << ", corridor flow fields " << n.flows
              << " (" << n.descents << " descents), refreshed HPA* cost rows " << n.hpaRows << " identical\n";
}

} // namespace aiverse::nav::test
