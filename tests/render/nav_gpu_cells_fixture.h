#pragma once
#include "nav_gpu_paths_fixture.h"
#include "engine/nav/GpuCellSearch.h"
#if AIVERSE_NAV_GPU_MAP_GRID   // runners that link the map grid (Linux Vulkan / GLES, Metal)
#include "engine/game/MapGrid.h"
#endif

// GPU twins of the caller-rule cell searches: cellAStar (octile and table heuristics, budgets and closest-cell
// fallbacks), HPA* intra-cluster costs and abstract routes (flat clusters and stitched clusters across a wrapped
// seam), flow-field values (full and per cluster, with penalties), entrance distances D and descent directions must
// equal the CPU functions bit for bit, over a grid with levels, closed cells, clearance and soft cells.
namespace aiverse::nav::test {

namespace cells_detail {
struct RuleGrid {
    int w = 0, h = 0;
    std::vector<uint8_t> open, level, clearance, soft;
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    bool canStep(int x0, int y0, int x1, int y1) const {
        if (!inside(x0, y0) || !inside(x1, y1)) return false;
        const size_t a = size_t(y0 * w + x0), b = size_t(y1 * w + x1);
        return open[a] && open[b] && std::abs(int(level[a]) - int(level[b])) <= 1;
    }
    bool stepK(int cell, int k) const {   // legal 8-neighbour step, no corner cutting
        const int cx = cell % w, cy = cell / w, nx = cx + kCellDx[k], ny = cy + kCellDy[k];
        if (!canStep(cx, cy, nx, ny)) return false;
        return k < 4 || (canStep(cx, cy, nx, cy) && canStep(cx, cy, cx, ny) && canStep(nx, cy, nx, ny) && canStep(cx, ny, nx, ny));
    }
};
inline RuleGrid makeRuleGrid(int w, int h, uint32_t seed) {
    Rng r(seed);
    RuleGrid g; g.w = w; g.h = h;
    const size_t n = size_t(w * h);
    g.open.assign(n, 1); g.level.assign(n, 0); g.clearance.assign(n, 3); g.soft.assign(n, 0);
    for (int k = 0; k < w * h / 90; ++k) {   // plateaus (levels 0..3, cliffs where they jump by 2+)
        const int x0 = int(r.next() % uint32_t(w)), y0 = int(r.next() % uint32_t(h)), rw = 3 + int(r.next() % 9), rh = 3 + int(r.next() % 9);
        const uint8_t lv = uint8_t(r.next() % 4);
        for (int y = y0; y < std::min(h, y0 + rh); ++y) for (int x = x0; x < std::min(w, x0 + rw); ++x) g.level[size_t(y * w + x)] = lv;
    }
    for (size_t c = 0; c < n; ++c) {
        if (r.next() % 100 < 9) g.open[c] = 0;
        g.clearance[c] = uint8_t(r.next() % 4);
        g.soft[c] = r.next() % 100 < 6;
    }
    return g;
}
inline int openCellOf(Rng& r, const RuleGrid& g) { for (;;) { const int c = int(r.next() % uint32_t(g.w * g.h)); if (g.open[size_t(c)]) return c; } }

struct Run {
    std::vector<std::array<uint32_t, 4>> res;
    std::vector<uint32_t> scratch, path;
    uint32_t stride = 0, pathCap = 0;
    uint32_t g(size_t q, uint32_t node) const { return scratch[q * stride + node]; }
    std::vector<int> cells(size_t q) const {
        std::vector<int> c;
        for (uint32_t k = 0; k < res[q][2]; ++k) c.push_back(int(path[q * pathCap + k]));
        return c;
    }
};
inline Run search(gfx::Device& d, GpuCellSearch& gs, const GpuCellData& data, const std::vector<GpuCellQuery>& qs, uint32_t heapCap) {
    Run out;
    uint32_t maxN = 1;
    for (const auto& q : qs) maxN = std::max(maxN, q.nodes);
    out.stride = 2 * maxN; out.pathCap = maxN + 1;
    Buffers b(d);
    const auto db = b.upload(data.words), qb = b.upload(gpuCellQueryWords(qs));
    const auto sb = b.make(size_t(out.stride) * qs.size() * 4), hb = b.make(size_t(heapCap) * qs.size() * 16);
    const auto rb = b.make(qs.size() * 16), pb = b.make(size_t(out.pathCap) * qs.size() * 4);
    GpuCellParams p;
    p.info = {uint32_t(qs.size()), out.stride, heapCap, out.pathCap};
    submit(d, [&] { return gs.encodeSearch(d, db, qb, sb, hb, rb, pb, p); });
    out.res = b.read<std::array<uint32_t, 4>>(rb, qs.size());
    out.scratch = b.read<uint32_t>(sb, size_t(out.stride) * qs.size());
    out.path = b.read<uint32_t>(pb, size_t(out.pathCap) * qs.size());
    for (size_t i = 0; i < qs.size(); ++i) require(!(out.res[i][3] & 6u), "cell search overflow " + std::to_string(i), d);
    return out;
}
inline uint32_t heapFor(const CellStepTable& t) { return uint32_t(t.steps.size()) + t.nodes() + 64; }

// Flow model over the rule grid and a flat HPA* graph (the CellFlowField model contract).
struct FlowModel {
    const RuleGrid& g;
    CellHpaGraph& G;
    int width() const { return g.w; }
    int clusterCount() const { return G.cw * G.ch; }
    int clusterOf(int cell) const { return cell < 0 ? -1 : ((cell / g.w) / CellHpaGraph::kC) * G.cw + (cell % g.w) / CellHpaGraph::kC; }
    void clusterRect(int c, int& x0, int& y0, int& cw, int& ch) const {
        if (c < 0) { x0 = y0 = 0; cw = g.w; ch = g.h; return; }
        const int k = CellHpaGraph::kC;
        x0 = (c % G.cw) * k; y0 = (c / G.cw) * k; cw = std::min(g.w, x0 + k) - x0; ch = std::min(g.h, y0 + k) - y0;
    }
    int neighbor(int cell, int k) const {
        const int x = cell % g.w + kCellDx[k], y = cell / g.w + kCellDy[k];
        return g.inside(x, y) ? y * g.w + x : -1;
    }
    bool stepInto(int v, int u, bool& diag) const {
        for (int k = 0; k < 8; ++k) if (neighbor(v, k) == u) { diag = k >= 4; return g.stepK(v, k); }
        return false;
    }
    bool stepTo(int cell, int k) const { return g.stepK(cell, k); }
    uint32_t penalty(int cell, int clear) const { return g.clearance[size_t(cell)] < clear ? 30u * uint32_t(clear - g.clearance[size_t(cell)]) : 0u; }
    CellFlowGraphView graph() { return {&G.nodes, &G.partners, &G.dist}; }
    uint32_t crossCost(int cell, int across) const { return (across % g.w != cell % g.w && across / g.w != cell / g.w) ? 14u : 10u; }
};
} // namespace cells_detail

inline void runCells(gfx::Device& d) {
    using namespace cells_detail;
    if (!GpuCellSearch::supported(d)) { std::cout << "NAV GPU cells SKIP\n"; return; }
    GpuCellSearch gs;
    require(gs.initialize(d), "compile cell search kernels", d);
    size_t astar = 0, partial = 0, costs = 0, routes = 0, flowCells = 0, dNodes = 0, descents = 0, seamRoutes = 0;
    for (uint32_t sc = 0; sc < 3; ++sc) {
        const int w = 40 + int(sc) * 13, h = 33 + int(sc) * 9;
        const RuleGrid g = makeRuleGrid(w, h, 9100 + sc);
        Rng r(9200 + sc);
        const std::string at = "cells scene " + std::to_string(sc);
        const size_t N = size_t(w * h);
        // ---- cellAStar: the map grid's step rules (clearance and soft surcharges), octile or table heuristic
        const int pathClear = int(sc) + 1;
        for (int mode = 0; mode < 2; ++mode) {
            struct Q { int s, t, maxNodes; };
            std::vector<Q> qs;
            for (int k = 0; k < 24; ++k) qs.push_back({openCellOf(r, g), openCellOf(r, g), k % 6 == 1 ? 20 + int(r.next() % 60) : 40000});
            GpuCellData data;
            std::vector<CellStepTable> tables;
            std::vector<GpuCellQuery> gq;
            for (const auto& q : qs) {
                auto steps = [&](int cur, auto&& relax) {
                    for (int k = 0; k < 8; ++k) {
                        if (!g.stepK(cur, k)) continue;
                        const int ni = (cur / w + kCellDy[k]) * w + cur % w + kCellDx[k];
                        uint32_t c = k >= 4 ? 14u : 10u;
                        if (g.clearance[size_t(ni)] < pathClear) c += 30u * uint32_t(pathClear - g.clearance[size_t(ni)]);
                        if (g.soft[size_t(ni)] && ni != q.t) c += 25u;
                        relax(ni, c);
                    }
                };
                tables.push_back(bakeCellSteps(N, steps));
                GpuCellQuery c;
                c.first = data.add(tables.back()); c.nodes = uint32_t(N); c.start = uint32_t(q.s); c.goal = uint32_t(q.t);
                c.maxSettled = uint32_t(q.maxNodes);
                if (mode == 0) { c.heuristic = uint32_t(GpuCellHeuristic::Octile); c.heurArg = uint32_t(w); }
                else {
                    std::vector<uint32_t> ht(N);
                    for (size_t v = 0; v < N; ++v) ht[v] = cell_hpa_detail::octile(int(v) % w, int(v) / w, q.t % w, q.t / w) * 9 / 10 + uint32_t(v % 3);
                    c.heuristic = uint32_t(GpuCellHeuristic::Table); c.heurArg = data.add(ht);
                }
                gq.push_back(c);
            }
            uint32_t heap = 0;
            for (auto& t : tables) heap = std::max(heap, heapFor(t));
            const Run run = search(d, gs, data, gq, heap);
            CellSearchScratch s;
            for (size_t i = 0; i < qs.size(); ++i) {
                const auto& q = qs[i];
                std::vector<int> cells;
                bool found = false;
                const auto& T = tables[i];
                auto steps = [&](int cur, auto&& relax) { for (uint32_t e = T.first[size_t(cur)]; e < T.first[size_t(cur) + 1]; ++e) relax(int(T.steps[e][0]), T.steps[e][1]); };
                if (mode == 0) found = cellAStar(s, N, q.s, q.t, q.maxNodes, [&](int v) { return cell_hpa_detail::octile(v % w, v / w, q.t % w, q.t / w); }, steps, cells);
                else found = cellAStar(s, N, q.s, q.t, q.maxNodes, [&](int v) { return cell_hpa_detail::octile(v % w, v / w, q.t % w, q.t / w) * 9 / 10 + uint32_t(v % 3); }, steps, cells);
                const std::string qa = at + " astar " + std::to_string(mode) + "/" + std::to_string(i);
                require(run.res[i][0] == (found ? 1u : 0u), qa + " found", d);
                require(run.cells(i) == cells, qa + " path", d);
                ++astar; partial += !found;
            }
        }
        // ---- flat HPA*: intra-cluster costs and abstract routes
        auto passable = [&](int x, int y) { return g.inside(x, y) && g.open[size_t(y * w + x)] != 0; };
        auto step = [&](int x, int y, int nx, int ny) {
            for (int k = 0; k < 8; ++k) if (x + kCellDx[k] == nx && y + kCellDy[k] == ny) return g.stepK(y * w + x, k);
            return false;
        };
        auto cross = [&](int x, int y, int nx, int ny) { return g.canStep(x, y, nx, ny) && g.canStep(nx, ny, x, y); };
        CellHpaGraph G;
        G.init(w, h, 0);
        cellHpaRefresh(G, w, h, cross, passable, step, [](int) {});
        {
            GpuCellData data;
            std::vector<GpuCellQuery> gq;
            std::vector<std::pair<int, size_t>> who;   // (cluster, entrance)
            uint32_t heap = 64;
            for (int c = 0; c < G.cw * G.ch; ++c) {
                if (G.nodes[size_t(c)].empty()) continue;
                std::vector<uint8_t> mask;
                cellHpaClusterMask(G, w, h, c, passable, step, mask);
                const int k = CellHpaGraph::kC, x0 = (c % G.cw) * k, y0 = (c / G.cw) * k, cwid = std::min(w, x0 + k) - x0, rows = std::min(h, y0 + k) - y0;
                const CellStepTable t = bakeCellMask(mask, cwid, rows);
                heap = std::max(heap, heapFor(t));
                const uint32_t f = data.add(t);
                for (size_t e = 0; e < G.nodes[size_t(c)].size(); ++e) {
                    const int src = G.nodes[size_t(c)][e];
                    GpuCellQuery q; q.first = f; q.nodes = t.nodes(); q.start = uint32_t((src / w - y0) * cwid + (src % w - x0));
                    gq.push_back(q); who.push_back({c, e});
                }
            }
            const Run run = search(d, gs, data, gq, heap);
            for (size_t i = 0; i < gq.size(); ++i) {
                const auto [c, e] = who[i];
                const auto& nodes = G.nodes[size_t(c)];
                const int k = CellHpaGraph::kC, x0 = (c % G.cw) * k, y0 = (c / G.cw) * k, cwid = std::min(w, x0 + k) - x0;
                for (size_t j = 0; j < nodes.size(); ++j) {
                    const uint32_t li = uint32_t((nodes[j] / w - y0) * cwid + (nodes[j] % w - x0));
                    require(run.g(i, li) == G.dist[size_t(c)][e * nodes.size() + j], at + " hpa cost", d);
                    ++costs;
                }
            }
        }
        for (int k = 0; k < 16; ++k) {
            const int s = openCellOf(r, g), t = openCellOf(r, g);
            const int sx = s % w, sy = s / w, gx = t % w, gy = t / w;
            std::vector<int> way;
            const bool ok = cellHpaRoute(G, w, h, sx, sy, gx, gy, passable, step, way);
            const int C = CellHpaGraph::kC, cs = (sy / C) * G.cw + sx / C, cg = (gy / C) * G.cw + gx / C;
            if (cs == cg) continue;
            // start / goal costs on the GPU, then the abstract route on the GPU
            GpuCellData data;
            std::vector<GpuCellQuery> gq;
            uint32_t heap = 64;
            for (int which = 0; which < 2; ++which) {
                const int c = which ? cg : cs, src = which ? t : s;
                std::vector<uint8_t> mask;
                cellHpaClusterMask(G, w, h, c, passable, step, mask);
                const int x0 = (c % G.cw) * C, y0 = (c / G.cw) * C, cwid = std::min(w, x0 + C) - x0, rows = std::min(h, y0 + C) - y0;
                const CellStepTable tb = bakeCellMask(mask, cwid, rows);
                heap = std::max(heap, heapFor(tb));
                GpuCellQuery q; q.first = data.add(tb); q.nodes = tb.nodes(); q.start = uint32_t((src / w - y0) * cwid + (src % w - x0));
                gq.push_back(q);
            }
            const Run ends = search(d, gs, data, gq, heap);
            std::vector<uint32_t> fromS, toT;
            for (int which = 0; which < 2; ++which) {
                const int c = which ? cg : cs;
                const int x0 = (c % G.cw) * C, y0 = (c / G.cw) * C, cwid = std::min(w, x0 + C) - x0;
                for (int cell : G.nodes[size_t(c)]) (which ? toT : fromS).push_back(ends.g(size_t(which), uint32_t((cell / w - y0) * cwid + (cell % w - x0))));
            }
            const CellRouteGraph rg = bakeCellHpaRoute(G, w, sx, sy, gx, gy, fromS, toT);
            GpuCellData rd;
            GpuCellQuery q; q.first = rd.add(rg.table); q.nodes = rg.table.nodes(); q.start = rg.start; q.goal = rg.goal;
            q.heuristic = uint32_t(GpuCellHeuristic::Table); q.heurArg = rd.add(rg.heur);
            const Run run = search(d, gs, rd, {q}, heapFor(rg.table));
            require(run.res[0][0] == (ok ? 1u : 0u), at + " hpa route found", d);
            if (ok) {
                std::vector<int> gw;
                for (int id : run.cells(0)) gw.push_back(rg.cellOf[size_t(id)]);
                require(gw == way, at + " hpa route", d);
            }
            ++routes;
        }
        // ---- flow fields: full field with penalties, per-cluster values from entrance D, D itself, descent
        FlowModel m{g, G};
        {
            std::vector<int32_t> seeds;
            const int goal = openCellOf(r, g);
            for (int k = 0; k < 8; ++k) { const int n = m.neighbor(goal, k); if (n >= 0 && g.open[size_t(n)]) seeds.push_back(n); }
            seeds.push_back(goal);
            std::sort(seeds.begin(), seeds.end());
            const int clear = int(sc % 3);
            std::vector<std::pair<int32_t, uint32_t>> sd;
            for (int32_t s : seeds) sd.push_back({s, 0u});
            std::vector<uint32_t> val;
            cellFlowLocal(m, -1, sd, clear, val);
            GpuCellData data;
            const CellStepTable ft = bakeFlowSteps(m, -1, clear);
            GpuCellQuery q; q.first = data.add(ft); q.nodes = ft.nodes();
            std::vector<std::array<uint32_t, 2>> sw;
            for (auto& [c, v] : sd) sw.push_back({uint32_t(c), v});
            q.seedCount = uint32_t(sw.size()); q.seeds = data.add(sw);
            const Run run = search(d, gs, data, {q}, heapFor(ft));
            for (size_t c = 0; c < N; ++c) require(run.g(0, uint32_t(c)) == val[c], at + " flow value", d);
            flowCells += N;
            // descent over the full field
            std::vector<uint32_t> kOf;
            const CellStepTable dt = bakeFlowDescent(m, N, clear, kOf);
            GpuCellData dd; dd.add(dt);
            Buffers b(d);
            const auto db = b.upload(dd.words), vb = b.upload(val), ob = b.make(N * 4);
            GpuCellParams p; p.info = {uint32_t(N), 0, 0, 0};
            submit(d, [&] { return gs.encodeDescent(d, db, vb, ob, p); });
            const auto o = b.read<uint32_t>(ob, N);
            for (size_t c = 0; c < N; ++c) {
                const int want = cellFlowDescent(m, int(c), val[c], clear, [&](int n) { return val[size_t(n)]; });
                require(o[c] == (want < 0 ? kGpuCellNone : [&] { for (uint32_t e = dt.first[c]; e < dt.first[c + 1]; ++e) if (int(kOf[e]) == want) return e; return kGpuCellNone - 1; }()), at + " descent", d);
                descents += want >= 0;
            }
            // hierarchical: D over the entrance graph, then cluster values seeded with D
            CellFlowField f;
            f.seeds = seeds;
            cellFlowComputeD(m, f);
            for (int c = 0; c < m.clusterCount(); ++c) cellFlowEnsureCluster(m, f, c);
            std::vector<int32_t> base;
            const CellStepTable et = bakeFlowEntrances(m, base);
            const auto es = flowEntranceSeeds(m, seeds, base);
            GpuCellData ed;
            GpuCellQuery eq; eq.first = ed.add(et); eq.nodes = et.nodes(); eq.seedCount = uint32_t(es.size()); eq.seeds = ed.add(es);
            const Run er = search(d, gs, ed, {eq}, heapFor(et));
            require(base == f.base, at + " entrance ids", d);
            for (uint32_t id = 0; id < et.nodes(); ++id) require(er.g(0, id) == f.D[id], at + " entrance D", d);
            dNodes += et.nodes();
            GpuCellData cd;
            std::vector<GpuCellQuery> cq;
            std::vector<std::vector<uint32_t>> want;
            uint32_t heap = 64;
            std::vector<CellStepTable> keep;
            for (int c = 0; c < m.clusterCount(); ++c) {
                std::vector<std::pair<int32_t, uint32_t>> csd;
                for (size_t i = 0; i < G.nodes[size_t(c)].size(); ++i) { const uint32_t dv = f.D[size_t(f.base[size_t(c)]) + i]; if (dv != CellFlowField::kInf) csd.push_back({G.nodes[size_t(c)][i], dv}); }
                for (int32_t s : seeds) if (m.clusterOf(s) == c) csd.push_back({s, 0u});
                std::sort(csd.begin(), csd.end());
                want.emplace_back();
                cellFlowLocal(m, c, csd, 0, want.back());
                keep.push_back(bakeFlowSteps(m, c, 0));
                heap = std::max(heap, heapFor(keep.back()));
                std::vector<std::array<uint32_t, 2>> lw;
                for (auto& [cell, v] : csd) lw.push_back({uint32_t(cellFlowLocalIndex(m, c, cell)), v});
                GpuCellQuery x; x.first = cd.add(keep.back()); x.nodes = keep.back().nodes(); x.seedCount = uint32_t(lw.size()); x.seeds = cd.add(lw);
                if (lw.empty()) { x.seedCount = 0; x.start = 0; x.maxSettled = 0; }
                cq.push_back(x);
            }
            const Run cr = search(d, gs, cd, cq, heap);
            for (size_t c = 0; c < cq.size(); ++c) {
                if (!cq[c].seedCount) continue;
                for (uint32_t li = 0; li < cq[c].nodes; ++li) require(cr.g(c, li) == want[c][li], at + " cluster flow value", d);
                flowCells += cq[c].nodes;
            }
        }
        // ---- stitched clusters (cellClusterHpa*): the grid wraps around in x, a seam joins the last and first columns
        {
            CellClusterTopo T;
            const int k = CellClusterTopo::kC;
            T.clusterOfCell.assign(N, -1);
            for (int cy = 0; cy * k < h; ++cy)
                for (int cx = 0; cx * k < w; ++cx) {
                    CellClusterTopo::Cluster cl; cl.gx0 = cx * k; cl.gy0 = cy * k; cl.cw = std::min(k, w - cx * k); cl.ch = std::min(k, h - cy * k);
                    for (int y = 0; y < cl.ch; ++y) for (int x = 0; x < cl.cw; ++x) T.clusterOfCell[size_t((cl.gy0 + y) * w + cl.gx0 + x)] = int32_t(T.clusters.size());
                    T.clusters.push_back(cl);
                }
            T.bodyFirst = {0, int32_t(T.clusters.size())};
            auto nb = [&](int cell, int kk) {
                const int x = (cell % w + kCellDx[kk] + w) % w, y = cell / w + kCellDy[kk];
                return y >= 0 && y < h ? y * w + x : -1;
            };
            auto okStep = [&](int a, int b) {
                if (a < 0 || b < 0 || !g.open[size_t(a)] || !g.open[size_t(b)]) return false;
                return std::abs(int(g.level[size_t(a)]) - int(g.level[size_t(b)])) <= 1;
            };
            auto canMove = [&](int cell, int kk) {
                const int n = nb(cell, kk);
                if (!okStep(cell, n)) return false;
                if (kk < 4) return true;
                const int ax = nb(cell, kCellDx[kk] > 0 ? 0 : 1), ay = nb(cell, kCellDy[kk] > 0 ? 2 : 3);
                return okStep(cell, ax) && okStep(cell, ay) && okStep(ax, n) && okStep(ay, n);
            };
            cellClusterTopoBorders(T, w, [&](int cell, int dir) { return nb(cell, dir); });
            CellClusterHpaGraph H;
            H.init(T, 0);
            cellClusterHpaRefresh(H, T, w, [](int) { return true; }, [&](int a, int b) { return okStep(a, b) && okStep(b, a); }, nb, canMove);
            GpuCellData data;
            std::vector<GpuCellQuery> gq;
            std::vector<std::pair<int, size_t>> who;
            uint32_t heap = 64;
            for (int c = 0; c < int(T.clusters.size()); ++c) {
                if (H.nodes[size_t(c)].empty()) continue;
                const CellStepTable t = bakeClusterSteps(T, w, c, nb, canMove);
                heap = std::max(heap, heapFor(t));
                const uint32_t f = data.add(t);
                const auto& C = T.clusters[size_t(c)];
                for (size_t e = 0; e < H.nodes[size_t(c)].size(); ++e) {
                    const int src = H.nodes[size_t(c)][e];
                    GpuCellQuery q; q.first = f; q.nodes = t.nodes(); q.start = uint32_t((src / w - C.gy0) * C.cw + (src % w - C.gx0));
                    gq.push_back(q); who.push_back({c, e});
                }
            }
            const Run run = search(d, gs, data, gq, heap);
            for (size_t i = 0; i < gq.size(); ++i) {
                const auto [c, e] = who[i];
                const auto& nodes = H.nodes[size_t(c)];
                const auto& C = T.clusters[size_t(c)];
                for (size_t j = 0; j < nodes.size(); ++j) {
                    require(run.g(i, uint32_t((nodes[j] / w - C.gy0) * C.cw + (nodes[j] % w - C.gx0))) == H.dist[size_t(c)][e * nodes.size() + j], at + " seam cost", d);
                    ++costs;
                }
            }
            for (int q = 0; q < 16; ++q) {
                const int s = openCellOf(r, g), t = openCellOf(r, g);
                auto heurCell = [&](int cell) {
                    const int dx0 = std::abs(cell % w - t % w), dx = std::min(dx0, w - dx0);
                    return cell_hpa_detail::octile(0, cell / w, dx, t / w);
                };
                std::vector<int> way;
                const bool ok = cellClusterHpaRoute(H, T, w, s, t, nb, canMove, heurCell, way);
                const int cs = T.clusterOfCell[size_t(s)], cg = T.clusterOfCell[size_t(t)];
                if (cs == cg) continue;
                GpuCellData ed;
                std::vector<GpuCellQuery> eq;
                uint32_t eh = 64;
                for (int which = 0; which < 2; ++which) {
                    const int c = which ? cg : cs, src = which ? t : s;
                    const CellStepTable tb = bakeClusterSteps(T, w, c, nb, canMove);
                    eh = std::max(eh, heapFor(tb));
                    const auto& C = T.clusters[size_t(c)];
                    GpuCellQuery x; x.first = ed.add(tb); x.nodes = tb.nodes(); x.start = uint32_t((src / w - C.gy0) * C.cw + (src % w - C.gx0));
                    eq.push_back(x);
                }
                const Run ends = search(d, gs, ed, eq, eh);
                std::vector<uint32_t> fromS, toT;
                for (int which = 0; which < 2; ++which) {
                    const int c = which ? cg : cs;
                    const auto& C = T.clusters[size_t(c)];
                    for (int cell : H.nodes[size_t(c)]) (which ? toT : fromS).push_back(ends.g(size_t(which), uint32_t((cell / w - C.gy0) * C.cw + (cell % w - C.gx0))));
                }
                const CellRouteGraph rg = bakeClusterHpaRoute(H, T, s, t, heurCell, fromS, toT);
                GpuCellData rd;
                GpuCellQuery x; x.first = rd.add(rg.table); x.nodes = rg.table.nodes(); x.start = rg.start; x.goal = rg.goal;
                x.heuristic = uint32_t(GpuCellHeuristic::Table); x.heurArg = rd.add(rg.heur);
                const Run rr = search(d, gs, rd, {x}, heapFor(rg.table));
                require(rr.res[0][0] == (ok ? 1u : 0u), at + " seam route found", d);
                if (ok) {
                    std::vector<int> gw;
                    for (int id : rr.cells(0)) gw.push_back(rg.cellOf[size_t(id)]);
                    require(gw == way, at + " seam route", d);
                    ++seamRoutes;
                }
            }
        }
    }
    // ---- the map grid's asynchronous requests with the A* stage as a GPU batch: begin on the CPU, search on the GPU
    //      over the grid's own step table, finish (string pulling) on the CPU; must equal findPath bit for bit
    size_t gridGpu = 0, gridWhole = 0;
#if AIVERSE_NAV_GPU_MAP_GRID
    constexpr uint8_t kGround = 1;   // the map grid's walking layer
    for (int big = 0; big < 2; ++big) {
        game::MapGrid g;
        const int W = big ? 260 : 72, H = big ? 70 : 56;
        g.init(W, H);
        Rng r(9300 + uint32_t(big));
        for (int k = 0; k < W * H / 12; ++k) g.flags[size_t(g.index(int(r.next() % uint32_t(W)), int(r.next() % uint32_t(H))))] = game::kCellWater;
        for (int x = 3; x < W - 3; ++x) if (x % 29) g.flags[size_t(g.index(x, H / 2))] = game::kCellWater;
        std::vector<game::MapPathJob> jobs;
        std::vector<CellStepTable> tables;
        GpuCellData data;
        std::vector<GpuCellQuery> gq;
        std::vector<std::vector<Vec3>> want;
        std::vector<bool> wantFound;
        for (int k = 0; k < 40; ++k) {
            const Vec3 a = g.cellCenter(int(r.next() % uint32_t(W)), int(r.next() % uint32_t(H))), b = g.cellCenter(int(r.next() % uint32_t(W)), int(r.next() % uint32_t(H)));
            game::MapPathJob j;
            j.from = a; j.to = b; j.layer = kGround; j.maxNodes = k % 7 == 3 ? 60 : 40000; j.clear = k % 3; j.soft = false;
            std::vector<Vec3> ref;
            const bool rf = g.findPath(a, b, kGround, ref, j.maxNodes, j.clear, false);
            if (g.beginPath(j)) { ++gridWhole; require(j.found == rf && j.out == ref, "map grid whole request", d); continue; }
            tables.push_back(g.pathStepTable(j));
            GpuCellQuery q;
            q.first = data.add(tables.back()); q.nodes = uint32_t(W * H); q.start = uint32_t(g.index(j.sx, j.sy)); q.goal = uint32_t(g.index(j.gx, j.gy));
            q.maxSettled = uint32_t(j.maxNodes); q.heuristic = uint32_t(GpuCellHeuristic::Octile); q.heurArg = uint32_t(W);
            gq.push_back(q); jobs.push_back(std::move(j)); want.push_back(ref); wantFound.push_back(rf);
        }
        if (gq.empty()) continue;
        uint32_t heap = 64;
        for (auto& t : tables) heap = std::max(heap, heapFor(t));
        const Run run = search(d, gs, data, gq, heap);
        for (size_t i = 0; i < jobs.size(); ++i) {
            g.finishPathCells(jobs[i], run.cells(i), run.res[i][0] != 0);
            require(jobs[i].found == wantFound[i] && jobs[i].out == want[i], "map grid GPU request " + std::to_string(i), d);
            ++gridGpu;
        }
    }
#endif
    gs.shutdown(d);
    std::cout << "NAV GPU cell searches parity PASS (" << astar << " cell A* paths, " << partial << " closest-cell; " << costs << " intra-cluster costs; "
              << routes << " flat routes, " << seamRoutes << " seam routes; " << flowCells << " flow values, " << dNodes << " entrance D, " << descents
              << " descents; map grid requests: " << gridGpu << " A* stages on the GPU, " << gridWhole << " answered before A*)\n";
}

} // namespace aiverse::nav::test
