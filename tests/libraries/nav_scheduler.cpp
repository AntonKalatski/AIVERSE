// NAV stage 2e: path request scheduler (priorities, aging, budget per tick, grid edits) and path cache.
#include "engine/nav/PathScheduler.h"
#include <cstdio>
#include <string>

using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };
NavGrid makeGrid(Rng& r, uint32_t w, uint32_t h) {
    NavGrid g(w, h);
    for (auto& c : g.cost) { const uint32_t x = r.next() % 100; c = x < 20 ? 0 : uint8_t(1 + (x % 6 == 0 ? r.next() % 4 : 0)); }
    return g;
}
uint32_t openCell(Rng& r, const NavGrid& g) { for (;;) { const uint32_t c = r.next() % g.cells(); if (g.cost[c]) return c; } }
bool samePath(const GridPath& a, const GridPath& b) { return a.cost == b.cost && a.cells == b.cells && a.viaLink == b.viaLink; }
GridPath fresh(const NavGrid& g, const GridLinks* L, uint32_t s, uint32_t t) { GridAStarQuery q; q.begin(g, s, t, L); return q.run(); }
} // namespace

int main() {
    Rng r{17};
    NavGrid g = makeGrid(r, 64, 48);
    std::vector<GridLink> ls;
    for (int i = 0; i < 6; ++i) { GridLink l; l.from = openCell(r, g); do l.to = openCell(r, g); while (l.to == l.from); l.cost = 20 + r.next() % 60; l.bidirectional = i % 2; ls.push_back(l); }
    GridLinks links(g.cells(), ls);

    // ---- every completion equals a fresh search on the grid of its tick; budget per tick respected; edits mid-flight
    {
        PathSchedulerConfig cfg; cfg.budgetPerTick = 300; cfg.maxActive = 3;
        GridPathScheduler sch(g, &links, cfg);
        std::vector<std::pair<uint32_t, uint32_t>> req(1);
        size_t done = 0, hits = 0, ticks = 0;
        uint64_t expansions = 0;
        for (uint64_t t = 0; t < 400 && (t < 60 || sch.pending() || sch.active()); ++t) {
            if (t < 60) for (int k = 0; k < 4; ++k) {
                const uint32_t s = k == 3 && req.size() > 4 ? req[req.size() - 3].first : openCell(r, g);
                const uint32_t e = k == 3 && req.size() > 4 ? req[req.size() - 3].second : openCell(r, g);
                const uint32_t id = sch.submit(s, e, int32_t(r.next() % 5), t);
                if (req.size() <= id) req.resize(id + 1);
                req[id] = {s, e};
            }
            if (t % 25 == 7) {   // close a few cells, sometimes open one
                std::vector<uint32_t> cells;
                bool opened = false;
                for (int k = 0; k < 5; ++k) { const uint32_t c = r.next() % g.cells(); if (g.cost[c]) { g.cost[c] = 0; cells.push_back(c); } }
                if (t % 50 == 7) { const uint32_t c = r.next() % g.cells(); if (!g.cost[c]) { g.cost[c] = 1; cells.push_back(c); opened = true; } }
                sch.gridChanged(cells, opened);
            }
            const auto out = sch.tick(t);
            uint64_t tickExp = 0;
            for (const auto& c : out) {
                check(samePath(c.path, fresh(g, &links, req[c.id].first, req[c.id].second)), "completion equals fresh search " + std::to_string(c.id));
                hits += c.cached;
                ++done;
            }
            for (const auto& c : out) tickExp += c.expansions;
            expansions += tickExp;
            ++ticks;
        }
        check(done == 240, "every request completes (" + std::to_string(done) + ")");
        check(hits > 0, "repeated requests hit the cache");
        std::printf("stream: 240 requests in %zu ticks, %zu cache hits, %llu expansions, all equal fresh searches\n", ticks, hits, (unsigned long long)expansions);
    }
    // ---- budget: no tick runs more expansions than its budget (measured on a single long search)
    {
        PathSchedulerConfig cfg; cfg.budgetPerTick = 50; cfg.maxActive = 1; cfg.cacheMode = PathCacheMode::Off;
        GridPathScheduler sch(g, &links, cfg);
        const uint32_t s = openCell(r, g), e = openCell(r, g);
        sch.submit(s, e, 0, 0);
        uint64_t t = 0;
        std::vector<PathCompletion> out;
        while (out.empty() && t < 100000) out = sch.tick(t++);
        GridAStarQuery q; q.begin(g, s, e, &links); q.run();
        check(out.size() == 1 && out[0].expansions == q.expanded() && t == (q.expanded() + 49) / 50, "long search spread over ceil(expansions / budget) ticks");
    }
    // ---- priorities and aging
    {
        PathSchedulerConfig cfg; cfg.budgetPerTick = 1; cfg.maxActive = 1; cfg.agingTicks = 0; cfg.cacheMode = PathCacheMode::Off;
        NavGrid open(16, 16);
        GridPathScheduler sch(open, nullptr, cfg);
        const uint32_t low = sch.submit(0, 255, 0, 0), high = sch.submit(255, 0, 5, 0), mid = sch.submit(17, 200, 2, 0);
        std::vector<uint32_t> order;
        for (uint64_t t = 0; order.size() < 3 && t < 1000; ++t) for (const auto& c : sch.tick(t)) order.push_back(c.id);
        check(order == std::vector<uint32_t>{high, mid, low}, "served by priority");
        // aging: a low request under a steady stream of high ones is served once it has waited long enough
        PathSchedulerConfig ag = cfg; ag.agingTicks = 10; ag.budgetPerTick = 20;
        GridPathScheduler s2(open, nullptr, ag);
        const uint32_t starving = s2.submit(0, 255, 0, 0);
        uint64_t servedAt = 0;
        for (uint64_t t = 0; t < 2000 && !servedAt; ++t) {
            for (int k = 0; k < 3; ++k) s2.submit(uint32_t((t + 37 * k) % 200), uint32_t(255 - (t + 11 * k) % 200), 3, t);
            for (const auto& c : s2.tick(t)) if (c.id == starving) servedAt = t;
        }
        check(servedAt > 0 && servedAt < 200, "aging serves the starving request (tick " + std::to_string(servedAt) + ")");
        PathSchedulerConfig noAge = ag; noAge.agingTicks = 0;
        GridPathScheduler s3(open, nullptr, noAge);
        const uint32_t starved = s3.submit(0, 255, 0, 0);
        bool served = false;
        for (uint64_t t = 0; t < 400; ++t) { for (int k = 0; k < 3; ++k) s3.submit(uint32_t((t + 37 * k) % 200), uint32_t(255 - (t + 11 * k) % 200), 3, t); for (const auto& c : s3.tick(t)) served |= c.id == starved; }
        check(!served, "without aging the low request waits");
        // cancel and re-prioritize
        GridPathScheduler s4(open, nullptr, cfg);
        const uint32_t a = s4.submit(0, 255, 0, 0), b = s4.submit(255, 0, 0, 0);
        check(s4.cancel(a) && !s4.cancel(a), "cancel");
        check(s4.setPriority(b, 9), "set priority");
        std::vector<uint32_t> got;
        for (uint64_t t = 0; t < 1000 && got.empty(); ++t) for (const auto& c : s4.tick(t)) got.push_back(c.id);
        check(got == std::vector<uint32_t>{b}, "cancelled request never completes");
    }
    // ---- cache modes
    {
        Rng q{5};
        NavGrid cg = makeGrid(q, 40, 40);
        GridLinks cl(cg.cells(), {GridLink{openCell(q, cg), openCell(q, cg), 15, true}});
        GridPathCache exact(64, PathCacheMode::Exact), cost(64, PathCacheMode::Cost);
        std::vector<std::pair<uint32_t, uint32_t>> pairs;
        for (int i = 0; i < 64; ++i) pairs.push_back({openCell(q, cg), openCell(q, cg)});
        for (auto [s, e] : pairs) { const auto p = fresh(cg, &cl, s, e); exact.store(s, e, p); cost.store(s, e, p); }
        // close cells: exact drops all; cost drops only paths through them, kept ones are still optimal
        std::vector<uint32_t> closed;
        for (int k = 0; k < 12; ++k) { const uint32_t c = openCell(q, cg); bool endpoint = false; for (auto [s, e] : pairs) endpoint |= c == s || c == e; if (!endpoint) { cg.cost[c] = 0; closed.push_back(c); } }
        exact.cellsChanged(closed, false, cg.width); cost.cellsChanged(closed, false, cg.width);
        check(exact.size() == 0, "exact mode clears on any change");
        size_t kept = 0;
        for (auto [s, e] : pairs) if (const GridPath* p = cost.find(s, e)) { ++kept; check(p->cost == fresh(cg, &cl, s, e).cost, "cost mode keeps optimal cost"); }
        check(kept > 0 && kept < pairs.size(), "cost mode keeps paths off the closed cells");
        // disabling the link drops only paths using it; opening a cell clears all
        cl.setEnabled(0, false);
        cost.linkChanged(0, false);
        for (auto [s, e] : pairs) if (const GridPath* p = cost.find(s, e)) check(p->cost == fresh(cg, &cl, s, e).cost, "cost mode after link off");
        cost.cellsChanged({closed[0]}, true, cg.width);
        check(cost.size() == 0, "opening clears");
        // LRU
        GridPathCache lru(3, PathCacheMode::Exact);
        lru.store(1, 2, {}); lru.store(3, 4, {}); lru.store(5, 6, {});
        lru.find(1, 2);
        lru.store(7, 8, {});
        check(lru.find(3, 4) == nullptr && lru.find(1, 2) && lru.find(5, 6) && lru.find(7, 8), "least recently used evicted");
        std::printf("cache: cost mode kept %zu of %zu paths after closing %zu cells\n", kept, pairs.size(), closed.size());
    }
    // ---- determinism: the same stream gives the same completions
    {
        Rng a{99}, b{99};
        auto run = [&](Rng& rr) {
            NavGrid gg = makeGrid(rr, 48, 48);
            PathSchedulerConfig cfg; cfg.budgetPerTick = 120; cfg.maxActive = 2;
            GridPathScheduler sch(gg, nullptr, cfg);
            std::vector<std::tuple<uint32_t, uint64_t, uint32_t, uint32_t>> log;
            for (uint64_t t = 0; t < 300; ++t) {
                if (t < 100) sch.submit(openCell(rr, gg), openCell(rr, gg), int32_t(rr.next() % 3), t);
                for (const auto& c : sch.tick(t)) log.push_back({c.id, c.doneTick, c.path.cost, c.expansions});
            }
            return log;
        };
        check(run(a) == run(b), "deterministic completions");
    }
    if (failures) { std::printf("nav scheduler: %d failures\n", failures); return 1; }
    std::printf("nav scheduler PASS\n");
    return 0;
}
