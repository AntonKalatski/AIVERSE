#pragma once
#include "nav_gpu_links_fixture.h"
#include "engine/nav/PathScheduler.h"

// NAV stage 2e GPU twin: the scheduler's batch backend. Requests leave the queue in scheduling order (takeBatch), run
// as GpuGridPathQueries AStar queries (one thread per request) and come back through finishBatch; the completions must
// equal the CPU scheduler's (same ids, paths, link flags, costs and expansions) bit for bit, cache hits included.
namespace aiverse::nav::test {

inline void runScheduler(gfx::Device& d) {
    if (!GpuGridPathQueries::supported(d)) { std::cout << "NAV GPU scheduler SKIP\n"; return; }
    GpuGridPathQueries gq;
    require(gq.initialize(d), "compile path query kernels", d);
    const NavGrid g = makeGrid(56, 40, 7300, 18, true);
    Rng r(7301);
    const GridLinks L = gpuRandomLinks(r, g, 9);
    const uint32_t N = g.cells(), pathCap = N + 1, heapCap = gpuPathHeapCapacity(N) + 64 * uint32_t(L.edgeCount());
    PathSchedulerConfig cfg;
    cfg.budgetPerTick = 0xffffffffu; cfg.maxActive = 1u << 20;   // CPU reference: everything finishes in its tick
    GridPathScheduler cpu(g, &L, cfg), gpu(g, &L, cfg);
    std::vector<std::pair<uint32_t, uint32_t>> history;
    size_t total = 0, hits = 0, viaLinks = 0, batches = 0;
    for (uint64_t t = 0; t < 6; ++t) {
        for (int k = 0; k < 40; ++k) {
            std::pair<uint32_t, uint32_t> q{openCell(r, g), openCell(r, g)};
            if (k % 7 == 3 && !history.empty()) q = history[r.next() % history.size()];   // repeats: cache hits
            history.push_back(q);
            const int32_t pr = int32_t(r.next() % 4);
            require(cpu.submit(q.first, q.second, pr, t) == gpu.submit(q.first, q.second, pr, t), "same ids", d);
        }
        auto want = cpu.tick(t);
        std::vector<PathCompletion> got;
        for (;;) {   // batches of up to 16 requests, as a frame budget would
            std::vector<PathCompletion> hit;
            const auto batch = gpu.takeBatch(t, 16, hit);
            got.insert(got.end(), hit.begin(), hit.end());
            if (batch.empty()) break;
            ++batches;
            std::vector<std::array<uint32_t, 4>> qs;
            for (const auto& b : batch) qs.push_back({b.start, b.goal, 0, 0});
            const uint32_t Q = uint32_t(qs.size());
            Buffers b(d);
            GpuGridPathBuffers gb;
            gb.cost = b.upload(linkedWords(g, L, N)); gb.queries = b.upload(qs);
            const uint32_t stride = gpuPathScratchStride(N, false, uint32_t(L.edgeCount()));
            gb.scratch = b.make(size_t(stride) * Q * 4); gb.heap = b.make(size_t(heapCap) * Q * 16);
            gb.results = b.make(size_t(Q) * 16); gb.path = b.make(size_t(pathCap) * Q * 4);
            auto p = params(g, Q, stride, heapCap, pathCap, 0);
            p.extra = {0, 0, N, uint32_t(L.linkCount())};
            submit(d, [&] { return gq.encodeQueries(d, GpuGridPathQueries::AStar, gb, p); });
            const auto res = b.read<std::array<uint32_t, 4>>(gb.results, Q);
            const auto path = b.read<uint32_t>(gb.path, size_t(pathCap) * Q);
            for (uint32_t i = 0; i < Q; ++i) {
                require(!(res[i][3] & 6u), "scheduler GPU overflow", d);
                GridPath gp;
                if (res[i][3] & 1u) {
                    gp.cost = res[i][0];
                    for (uint32_t k = 0; k < res[i][2]; ++k) {
                        const uint32_t w = path[size_t(i) * pathCap + k];
                        gp.cells.push_back(w & ~kGpuPathViaLink);
                        gp.viaLink.push_back(0);
                        if (w & kGpuPathViaLink) {   // flag only: recover the link index from the CPU edge table
                            const uint32_t from = gp.cells[k - 1], to = gp.cells[k];
                            uint32_t best = 0, bestCost = ~0u;
                            L.forOut(from, [&](uint32_t e) {
                                const auto& x = L.edge(e);
                                if (L.enabled(e) && x.to == to && x.cost < bestCost) { bestCost = x.cost; best = x.link + 1; }
                            });
                            gp.viaLink.back() = best;
                        }
                    }
                }
                got.push_back(gpu.finishBatch(batch[i], std::move(gp), res[i][1], t));
            }
        }
        std::sort(want.begin(), want.end(), [](const PathCompletion& a, const PathCompletion& b) { return a.id < b.id; });
        std::sort(got.begin(), got.end(), [](const PathCompletion& a, const PathCompletion& b) { return a.id < b.id; });
        require(want.size() == got.size(), "same completions per tick", d);
        for (size_t i = 0; i < want.size(); ++i) {
            const auto& a = want[i];
            const auto& b = got[i];
            const std::string at = "request " + std::to_string(a.id) + " (cached " + std::to_string(a.cached) + "/" + std::to_string(b.cached) +
                                   ", cost " + std::to_string(a.path.cost) + "/" + std::to_string(b.path.cost) + ", cells " +
                                   std::to_string(a.path.cells.size()) + "/" + std::to_string(b.path.cells.size()) + ")";
            require(a.id == b.id && a.cached == b.cached && a.path.cost == b.path.cost && a.path.cells == b.path.cells, at + " path", d);
            require(a.cached || (a.expansions == b.expansions && a.path.viaLink == b.path.viaLink), at + " expansions / links", d);
            hits += a.cached;
            for (uint32_t v : a.path.viaLink) viaLinks += v != 0;
        }
        total += want.size();
    }
    std::cout << "NAV GPU scheduler parity PASS (" << total << " requests over 6 ticks in " << batches << " GPU batches, " << hits
              << " cache hits, " << viaLinks << " link steps)\n";
}

} // namespace aiverse::nav::test
