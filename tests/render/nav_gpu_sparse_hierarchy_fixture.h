#pragma once
#include <chrono>
#include "nav_gpu_grid_fixture.h"
#include "engine/nav/GpuSparseVolumeHierarchy.h"
#include <optional>

// Sparse volume hierarchy GPU twins (NAV stage 3a): intra-cluster cost tables (one thread per cluster) and whole
// queries (abstract A* with closed-form clusters and off-mesh links, refinement to voxels; one thread per query) must
// equal SparseVolumeHierarchy bit for bit: tables, found / expanded / cost / abstract length / touched nodes and every
// path voxel with its link flag.
namespace aiverse::nav::test {

namespace sparse_hier_fixture {
struct Scene {
    std::string name;
    SparseNavVolume vol;
    std::vector<NavVoxel> anchors;
    std::vector<GridLink> links;
    struct Q { NavVoxel s, t; uint32_t maxE; uint32_t inflate = SparseVolumeHierarchy::kDefaultInflateShift; };
    std::vector<Q> queries;
};
inline NavVoxel randomFree(const SparseNavVolume& v, Rng& r, NavVoxel lo, NavVoxel hi) {
    for (;;) {
        const NavVoxel p{lo[0] + int32_t(r.next() % uint32_t(hi[0] - lo[0])), lo[1] + int32_t(r.next() % uint32_t(hi[1] - lo[1])),
                         lo[2] + int32_t(r.next() % uint32_t(hi[2] - lo[2]))};
        if (!v.solid(p)) return p;
    }
}
inline std::vector<Scene> scenes() {
    std::vector<Scene> out;
    // dense random scenes with walls, unaligned bounds, links on some
    for (uint32_t sc = 0; sc < 4; ++sc) {
        Rng r(9300 + sc);
        VolumeGrid g; g.nx = 19 + int32_t(sc * 5); g.ny = 11 + int32_t(sc * 3); g.nz = 14 + int32_t(sc * 2);
        g.blocked.assign(size_t(g.nx) * g.ny * g.nz, 0);
        for (auto& c : g.blocked) c = r.next() % 100 < (sc % 2 ? 26u : 14u);
        for (int32_t z = 0; z < g.nz; ++z) for (int32_t y = 0; y < g.ny; ++y) if (sc == 2 || r.next() % 6) g.blocked[g.index(g.nx / 2, y, z)] = 1;
        Scene s;
        s.name = "dense " + std::to_string(sc);
        s.vol = sparseNavFromGrid(g);
        if (sc) {
            for (int k = 0; k < 6; ++k) {
                const NavVoxel a = randomFree(s.vol, r, {0, 0, 0}, s.vol.hi);
                if (std::find(s.anchors.begin(), s.anchors.end(), a) == s.anchors.end()) s.anchors.push_back(a);
            }
            for (uint32_t k = 0; k < 3 + sc; ++k) {
                GridLink l; l.from = r.next() % uint32_t(s.anchors.size()); do l.to = r.next() % uint32_t(s.anchors.size()); while (l.to == l.from);
                l.cost = 20 + r.next() % 60; l.bidirectional = k % 2 == 0; l.enabled = k % 4 != 3;
                s.links.push_back(l);
            }
        }
        for (int k = 0; k < 24; ++k)
            s.queries.push_back({randomFree(s.vol, r, {0, 0, 0}, s.vol.hi), randomFree(s.vol, r, {0, 0, 0}, s.vol.hi), k % 6 == 2 ? 3u + r.next() % 20 : 1u << 20,
                                 k % 2 ? 0u : SparseVolumeHierarchy::kDefaultInflateShift});
        s.queries.push_back({s.queries[0].s, s.queries[0].s, 1u << 20});   // s == t
        s.queries.push_back({s.queries[0].s, {g.nx / 2, 0, 0}, 1u << 20}); // solid goal (CPU: no answer)
        out.push_back(std::move(s));
    }
    // open air, 4096^3 bounds, a few mixed bricks: queries cross closed-form clusters
    {
        Rng r(9400);
        Scene s;
        s.name = "open air 4096^3";
        s.vol.lo = {0, 0, 0}; s.vol.hi = {4096, 4096, 4096};
        std::vector<NavVoxel> keys;
        for (int k = 0; k < 14; ++k) keys.push_back({255 + int32_t(r.next() % 6), 255 + int32_t(r.next() % 6), 255 + int32_t(r.next() % 6)});
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        for (const NavVoxel& k : keys) {
            std::array<uint32_t, kNavBrickMaskWords> m{};
            for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if (r.next() % 3 == 0) m[l >> 5] |= 1u << (l & 31u);
            sparse_nav_detail::appendBrick(s.vol, k, m);
        }
        // ends in absent (open) bricks around the obstacles: always reachable, so no query explores the whole bounds
        const NavVoxel lo{2020, 2020, 2020}, hi{2100, 2100, 2100};
        auto open = [&] { for (;;) { const NavVoxel v = randomFree(s.vol, r, lo, hi); if (s.vol.findBrick(navBrickOf(v)) < 0) return v; } };
        for (int k = 0; k < 10; ++k) s.queries.push_back({open(), open(), k == 4 ? 40u : 1u << 20});
        s.queries.push_back({{100, 100, 100}, {400, 300, 250}, 1u << 20});   // open space only: closed-form clusters
        out.push_back(std::move(s));
    }
    // rock with negative coordinates: a tunnel of free / narrowed bricks and a pocket reached only over a link
    {
        Rng r(9500);
        Scene s;
        s.name = "rock tunnel (negative keys)";
        s.vol.lo = {-1024, -1024, -1024}; s.vol.hi = {1024, 1024, 1024}; s.vol.backgroundSolid = true;
        std::vector<std::pair<NavVoxel, std::array<uint32_t, kNavBrickMaskWords>>> tb;
        for (int32_t x = -20; x < 4; ++x) {
            std::array<uint32_t, kNavBrickMaskWords> m{};
            if (x % 5 == 0) for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if (l % 64 >= 20 || r.next() % 5 == 0) m[l >> 5] |= 1u << (l & 31u);
            tb.push_back({{x, -3, -7}, m});
        }
        for (int32_t y = -2; y < 3; ++y) tb.push_back({{3, y, -7}, {}});
        tb.push_back({{10, 10, 10}, {}});   // sealed pocket
        std::sort(tb.begin(), tb.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [k, m] : tb) sparse_nav_detail::appendBrick(s.vol, k, m);
        const NavVoxel a0 = randomFree(s.vol, r, {-160, -24, -56}, {-152, -16, -48}), st = randomFree(s.vol, r, {-160, -24, -56}, {-144, -16, -48});
        s.anchors = {a0, {84, 84, 84}, {28, 20, -52}};
        s.links = {GridLink{0, 1, 90, true, true, 1}, GridLink{2, 1, 40, false, true, 1}};
        s.queries.push_back({st, {29, 21, -50}, 1u << 20});
        s.queries.push_back({{29, 21, -50}, st, 1u << 20});
        s.queries.push_back({randomFree(s.vol, r, {-120, -24, -56}, {-80, -16, -48}), {85, 83, 86}, 1u << 20});   // only over a link
        s.queries.push_back({{85, 83, 86}, randomFree(s.vol, r, {-70, -24, -56}, {-50, -16, -48}), 1u << 20});
        for (int k = 0; k < 6; ++k) s.queries.push_back({randomFree(s.vol, r, {-160, -24, -56}, {32, 24, -48}), randomFree(s.vol, r, {-160, -24, -56}, {32, 24, -48}), 1u << 20});
        out.push_back(std::move(s));
    }
    return out;
}
} // namespace sparse_hier_fixture

inline void runSparseHierarchy(gfx::Device& d) {
    if (!GpuSparseVolumeHierarchy::supported(d)) { std::cout << "NAV GPU sparse hierarchy SKIP\n"; return; }
    GpuSparseVolumeHierarchy gh;
    require(gh.initialize(d), "compile sparse hierarchy kernels", d);
    size_t clustersChecked = 0, distWords = 0, queries = 0, found = 0, voxels = 0, linkSteps = 0, closedNodes = 0, budget = 0;
    double slowest = 0;   // longest single submission (seconds)
    for (const auto& sc : sparse_hier_fixture::scenes()) {
        SparseVolumeHierarchy H;
        require(H.build(sc.vol, sc.anchors), sc.name + " build", d);
        const GridLinks links(uint32_t(sc.anchors.size()), sc.links);
        const GridLinks* L = links.empty() ? nullptr : &links;
        const auto data = gpuSparseHierarchyData(H, L);
        Buffers b(d);
        const auto db = b.upload(data.words);
        // intra-cluster tables: one row (one brick Dijkstra) per thread, at most 32 threads per submission (mobile GPUs
        // lose the device when one submission runs for seconds)
        const auto distb = b.make(size_t(std::max(1u, data.distWords)) * 4);
        const uint32_t slots = std::max(1u, data.maxClusterNodes), chunk = std::max(1u, 32u / slots);
        const auto cs = b.make(size_t(chunk) * slots * gpuSparseCostStride() * 4), ch = b.make(size_t(chunk) * slots * kGpuSparseBrickHeap * 16);
        for (uint32_t first = 0; first < data.clusters; first += chunk) {
            GpuSparseHierarchyParams cp = gpuSparseHierarchyParams(data, std::min(chunk, data.clusters - first), gpuSparseCostStride(), kGpuSparseBrickHeap);
            cp.info[3] = first;
            cp.caps[2] = slots;
            const auto t0 = std::chrono::steady_clock::now();
            submit(d, [&] { return gh.encodeCosts(d, db, distb, cs, ch, cp); });
            slowest = std::max(slowest, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        }
        const auto wantDist = gpuSparseHierarchyDist(H);
        if (data.distWords) {
            const auto gotDist = b.read<uint32_t>(distb, data.distWords);
            for (size_t k = 0; k < gotDist.size(); ++k) require(gotDist[k] == wantDist[k], sc.name + " intra-cluster cost word " + std::to_string(k), d);
        }
        clustersChecked += data.clusters; distWords += data.distWords;
        // queries
        std::vector<std::optional<SparseHierarchyPath>> cpu;
        uint32_t nodeCap = 16, pathCap = 2;
        for (const auto& q : sc.queries) {
            cpu.push_back(H.findPath(q.s, q.t, L, q.maxE, q.inflate));
            if (cpu.back()) { nodeCap = std::max(nodeCap, cpu.back()->touched + 16); pathCap = std::max(pathCap, uint32_t(cpu.back()->voxels.size()) + 1); }
        }
        const uint32_t hashCap = 2 * nodeCap + 1, rowCap = data.maxClusterNodes + 1;
        const uint32_t heapCap = std::max(kGpuSparseBrickHeap, nodeCap * 32), Q = uint32_t(sc.queries.size());
        const uint32_t stride = gpuSparseQueryStride(nodeCap, hashCap, rowCap, data.edges);
        std::vector<std::array<uint32_t, 4>> qw;
        for (const auto& q : sc.queries) {
            qw.push_back({uint32_t(q.s[0]), uint32_t(q.s[1]), uint32_t(q.s[2]), q.maxE});
            qw.push_back({uint32_t(q.t[0]), uint32_t(q.t[1]), uint32_t(q.t[2]), q.inflate});
        }
        // Short submissions (mobile): Adreno (Galaxy A05s) faults and loses the device when one submission runs
        // for seconds, and a query thread may expand up to 2^20 nodes, so the queries go a few per submission.
        const uint32_t kQueryBatch = 2;
        std::vector<std::array<uint32_t, 4>> res(size_t(Q) * 2), path(size_t(pathCap) * Q);
        for (uint32_t first = 0; first < Q; first += kQueryBatch) {
            const uint32_t m = std::min(kQueryBatch, Q - first);
            const auto qb = b.upload(std::vector<std::array<uint32_t, 4>>(qw.begin() + std::ptrdiff_t(2 * first), qw.begin() + std::ptrdiff_t(2 * (first + m))));
            const auto sb = b.make(size_t(stride) * m * 4), hb = b.make(size_t(heapCap) * m * 16);
            const auto rb = b.make(size_t(m) * 32), pb = b.make(size_t(pathCap) * m * 16);
            const GpuSparseHierarchyParams p = gpuSparseHierarchyParams(data, m, stride, heapCap, pathCap, nodeCap, hashCap, rowCap);
            const auto t0 = std::chrono::steady_clock::now();
            submit(d, [&] { return gh.encodeQueries(d, db, distb, qb, sb, hb, rb, pb, p); });
            slowest = std::max(slowest, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            const auto r = b.read<std::array<uint32_t, 4>>(rb, size_t(m) * 2);
            const auto pp = b.read<std::array<uint32_t, 4>>(pb, size_t(pathCap) * m);
            std::copy(r.begin(), r.end(), res.begin() + std::ptrdiff_t(2 * first));
            std::copy(pp.begin(), pp.end(), path.begin() + std::ptrdiff_t(size_t(pathCap) * first));
        }
        for (uint32_t i = 0; i < Q; ++i) {
            const std::string at = sc.name + " query " + std::to_string(i);
            const auto& r0 = res[2 * i];
            const auto& r1 = res[2 * i + 1];
            if (!cpu[i]) { require(r0[3] == 8u && r0[0] == 0u, at + " solid end", d); ++queries; continue; }
            const auto& c = *cpu[i];
            require(r0[3] == 0u, at + " status " + std::to_string(r0[3]), d);
            require(r0[0] == (c.found ? 1u : 0u) && r0[1] == c.expanded, at + " found / expanded (" + std::to_string(r0[1]) + " vs " + std::to_string(c.expanded) + ")", d);
            require(r1[2] == c.touched, at + " touched nodes", d);
            if (c.found) {
                require(r1[0] == c.cost && r1[1] == c.abstract.size() && r0[2] == c.voxels.size(), at + " cost / abstract / length", d);
                for (size_t k = 0; k < c.voxels.size(); ++k) {
                    const auto& w = path[size_t(i) * pathCap + k];
                    require(int32_t(w[0]) == c.voxels[k][0] && int32_t(w[1]) == c.voxels[k][1] && int32_t(w[2]) == c.voxels[k][2] && w[3] == c.viaLink[k],
                            at + " voxel " + std::to_string(k), d);
                    linkSteps += c.viaLink[k] != 0;
                }
                ++found; voxels += c.voxels.size();
                for (const auto& v : c.abstract) closedNodes += H.cached(navBrickOf(v)) == nullptr;
            } else if (c.expanded > sc.queries[i].maxE) {
                ++budget;
            }
            ++queries;
        }
    }
    require(found > 0 && linkSteps > 0 && closedNodes > 0 && budget > 0, "sparse hierarchy coverage", d);
    std::cout << "NAV GPU sparse hierarchy parity PASS (" << clustersChecked << " cluster tables, " << distWords << " cost words; " << queries
              << " queries, " << found << " found, " << budget << " budget-limited, " << voxels << " path voxels, " << linkSteps << " link steps, "
              << closedNodes << " closed-form abstract nodes; longest submission " << slowest << " s)\n";
    gh.shutdown(d);
}

} // namespace aiverse::nav::test
