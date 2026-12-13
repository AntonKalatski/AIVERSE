// HPA* over a cell grid whose step rules belong to the caller (NAV). Moved from engine/game (MapHpa.cpp: the map
// grid's flat HPA*); results are bit-identical (golden test nav_path_search_migration_golden).
//
// The grid is cut into kC x kC clusters. Entrances: runs of cell pairs that can step across a cluster border; a
// short run keeps its middle, a long one (>= 6) both ends. Clusters link their entrances with intra-cluster costs
// (Dijkstra over the cluster's move mask, 10 straight / 14 diagonal) and the one-step border crossings. The graph is
// a pure function of the cells: dirty clusters (and their neighbours) are rebuilt by cellHpaRefresh. cellHpaRoute
// returns the abstract route start, entrances..., goal (consecutive cells share a cluster or a border step).
// Model callbacks: passable(x, y), step(x, y, nx, ny) (a legal single step), cross(x, y, nx, ny) (a legal border
// crossing both ways).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>
#include "engine/nav/BestFirstSearch.h"
#include "engine/nav/CellGridSearch.h"

namespace aiverse::nav {

struct CellHpaGraph {
    static constexpr int kC = 16;
    uint8_t layer = 0;
    int cw = 0, ch = 0;
    bool anyDirty = true;
    std::vector<uint8_t> dirty;                                   // per cluster
    std::vector<std::vector<std::pair<int32_t, int32_t>>> eastT;  // per cluster: (own cell, east neighbour cell)
    std::vector<std::vector<std::pair<int32_t, int32_t>>> southT; // per cluster: (own cell, south neighbour cell)
    std::vector<std::vector<int32_t>> nodes;                      // per cluster: sorted entrance cells
    std::vector<std::vector<std::vector<int32_t>>> partners;      // per cluster, per node: cells across the border
    std::vector<std::vector<uint32_t>> dist;                      // per cluster: k*k intra costs (UINT32_MAX: none)
    void init(int w, int h, uint8_t pathLayer) {
        layer = pathLayer;
        cw = (w + kC - 1) / kC; ch = (h + kC - 1) / kC;
        const size_t n = size_t(cw * ch);
        dirty.assign(n, 1); anyDirty = true;
        eastT.assign(n, {}); southT.assign(n, {});
        nodes.assign(n, {}); partners.assign(n, {}); dist.assign(n, {});
    }
};

namespace cell_hpa_detail {
inline uint32_t octile(int ax, int ay, int bx, int by) {
    const uint32_t dx = uint32_t(std::abs(ax - bx)), dy = uint32_t(std::abs(ay - by));
    return 10 * (dx + dy) - 6 * std::min(dx, dy);
}
} // namespace cell_hpa_detail

// Transitions across the east (or south) border of cluster c.
template <class Cross>
void cellHpaBorder(CellHpaGraph& G, int w, int h, int c, bool east, Cross&& cross) {
    auto& out = east ? G.eastT[size_t(c)] : G.southT[size_t(c)];
    out.clear();
    const int k = CellHpaGraph::kC, cx = c % G.cw, cy = c / G.cw;
    if (east ? cx + 1 >= G.cw : cy + 1 >= G.ch) return;
    const int len = east ? std::min(k, h - cy * k) : std::min(k, w - cx * k);
    auto pairAt = [&](int i, int& a, int& b) {
        const int x = east ? cx * k + k - 1 : cx * k + i, y = east ? cy * k + i : cy * k + k - 1;
        const int nx = east ? x + 1 : x, ny = east ? y : y + 1;
        a = y * w + x; b = ny * w + nx;
        return cross(x, y, nx, ny);
    };
    int runStart = -1;
    for (int i = 0; i <= len; ++i) {
        int a = 0, b = 0;
        const bool ok = i < len && pairAt(i, a, b);
        if (ok && runStart < 0) runStart = i;
        if (!ok && runStart >= 0) {
            const int r0 = runStart, r1 = i - 1;
            const std::vector<int> picks = r1 - r0 + 1 >= 6 ? std::vector<int>{r0, r1} : std::vector<int>{(r0 + r1) / 2};
            for (int p : picks) { int pa, pb; pairAt(p, pa, pb); out.push_back({pa, pb}); }
            runStart = -1;
        }
    }
}

// Move mask of cluster c.
template <class Passable, class Step>
void cellHpaClusterMask(const CellHpaGraph& G, int w, int h, int c, Passable&& passable, Step&& step, std::vector<uint8_t>& mask) {
    const int k = CellHpaGraph::kC, x0 = (c % G.cw) * k, y0 = (c / G.cw) * k;
    cellClusterMask(x0, y0, std::min(w, x0 + k), std::min(h, y0 + k), passable, step, mask);
}
// Costs from cell src to every cell of cluster c (local indices).
inline void cellHpaClusterCosts(const CellHpaGraph& G, int w, int h, int c, int src, const std::vector<uint8_t>& mask, std::vector<uint32_t>& d) {
    const int k = CellHpaGraph::kC, x0 = (c % G.cw) * k, y0 = (c / G.cw) * k;
    const int x1 = std::min(w, x0 + k), y1 = std::min(h, y0 + k), cwid = x1 - x0;
    cellMaskDijkstra(mask, cwid, y1 - y0, ((src / w) - y0) * cwid + (src % w - x0), d);
}

// Entrances of cluster c (from its own and its west / north neighbours' borders) and their intra costs.
template <class Passable, class Step>
void cellHpaCluster(CellHpaGraph& G, int w, int h, int c, Passable&& passable, Step&& step) {
    const int cx = c % G.cw, cy = c / G.cw;
    std::vector<std::pair<int32_t, int32_t>> links;   // (own entrance cell, cell across the border)
    for (auto& t : G.eastT[size_t(c)]) links.push_back({t.first, t.second});
    for (auto& t : G.southT[size_t(c)]) links.push_back({t.first, t.second});
    if (cx > 0) for (auto& t : G.eastT[size_t(c - 1)]) links.push_back({t.second, t.first});
    if (cy > 0) for (auto& t : G.southT[size_t(c - G.cw)]) links.push_back({t.second, t.first});
    std::sort(links.begin(), links.end());
    auto& nodes = G.nodes[size_t(c)];
    auto& part = G.partners[size_t(c)];
    nodes.clear(); part.clear();
    for (auto& [a, b] : links) {
        if (nodes.empty() || nodes.back() != a) { nodes.push_back(a); part.push_back({}); }
        part.back().push_back(b);
    }
    const size_t k = nodes.size();
    auto& dist = G.dist[size_t(c)];
    dist.assign(k * k, UINT32_MAX);
    const int x0 = cx * CellHpaGraph::kC, y0 = cy * CellHpaGraph::kC, cwid = std::min(w, x0 + CellHpaGraph::kC) - x0;
    std::vector<uint32_t> d;
    std::vector<uint8_t> mask;
    if (k) cellHpaClusterMask(G, w, h, c, passable, step, mask);
    for (size_t i = 0; i < k; ++i) {
        cellHpaClusterCosts(G, w, h, c, nodes[i], mask, d);
        for (size_t j = 0; j < k; ++j) {
            const int x = nodes[j] % w, y = nodes[j] / w;
            dist[i * k + j] = d[size_t((y - y0) * cwid + (x - x0))];
        }
    }
}

// Rebuilds dirty clusters (borders of each dirty cluster and its west / north neighbours, then the clusters and
// their 4 neighbours). onRebuilt(c) is called per rebuilt cluster in index order; returns the count.
template <class Cross, class Passable, class Step, class OnRebuilt>
size_t cellHpaRefresh(CellHpaGraph& G, int w, int h, Cross&& cross, Passable&& passable, Step&& step, OnRebuilt&& onRebuilt) {
    if (!G.anyDirty) return 0;
    size_t rebuilt = 0;
    G.anyDirty = false;
    const int n = G.cw * G.ch;
    std::vector<uint8_t> rebuild(size_t(n), 0);
    for (int c = 0; c < n; ++c) {
        if (!G.dirty[size_t(c)]) continue;
        const int cx = c % G.cw, cy = c / G.cw;
        cellHpaBorder(G, w, h, c, true, cross); cellHpaBorder(G, w, h, c, false, cross);
        if (cx > 0) cellHpaBorder(G, w, h, c - 1, true, cross);
        if (cy > 0) cellHpaBorder(G, w, h, c - G.cw, false, cross);
        rebuild[size_t(c)] = 1;
        if (cx > 0) rebuild[size_t(c - 1)] = 1;
        if (cx + 1 < G.cw) rebuild[size_t(c + 1)] = 1;
        if (cy > 0) rebuild[size_t(c - G.cw)] = 1;
        if (cy + 1 < G.ch) rebuild[size_t(c + G.cw)] = 1;
    }
    for (int c = 0; c < n; ++c) if (rebuild[size_t(c)]) { cellHpaCluster(G, w, h, c, passable, step); ++rebuilt; onRebuilt(c); }
    std::fill(G.dirty.begin(), G.dirty.end(), 0);
    return rebuilt;
}

// Abstract route over a refreshed graph: start cell, entrance cells..., goal cell. False when start and goal share a
// cluster (the caller searches directly) or no route exists.
template <class Passable, class Step>
bool cellHpaRoute(const CellHpaGraph& G, int w, int h, int sx, int sy, int gx, int gy, Passable&& passable, Step&& step, std::vector<int>& way) {
    constexpr uint32_t kInf = UINT32_MAX;
    const int k = CellHpaGraph::kC;
    const int cs = (sy / k) * G.cw + sx / k, cg = (gy / k) * G.cw + gx / k;
    if (cs == cg) return false;
    // abstract node ids: cluster bases + entrance index; start / goal come last
    const int nc = G.cw * G.ch;
    std::vector<int32_t> base(size_t(nc) + 1, 0);
    for (int c = 0; c < nc; ++c) base[size_t(c) + 1] = base[size_t(c)] + int32_t(G.nodes[size_t(c)].size());
    const int32_t N = base[size_t(nc)], S = N, T = N + 1;
    auto clusterOf = [&](int cell) { return ((cell / w) / k) * G.cw + (cell % w) / k; };
    auto idOf = [&](int cell) {  // entrance cell -> abstract id (-1 if not an entrance)
        const int c = clusterOf(cell);
        auto& nd = G.nodes[size_t(c)];
        auto it = std::lower_bound(nd.begin(), nd.end(), cell);
        return it != nd.end() && *it == cell ? base[size_t(c)] + int32_t(it - nd.begin()) : -1;
    };
    auto cellOf = [&](int32_t id) {
        if (id == S) return sy * w + sx;
        if (id == T) return gy * w + gx;
        const int c = int(std::upper_bound(base.begin(), base.end(), id) - base.begin()) - 1;
        return int(G.nodes[size_t(c)][size_t(id - base[size_t(c)])]);
    };
    // start / goal costs to the entrances of their clusters
    std::vector<uint32_t> d;
    std::vector<uint8_t> mask;
    auto localCost = [&](int c, const std::vector<uint32_t>& dd, int cell) {
        const int x0 = (c % G.cw) * k, y0 = (c / G.cw) * k, cwid = std::min(w, x0 + k) - x0;
        return dd[size_t((cell / w - y0) * cwid + (cell % w - x0))];
    };
    std::vector<uint32_t> fromS(G.nodes[size_t(cs)].size()), toT(G.nodes[size_t(cg)].size());
    cellHpaClusterMask(G, w, h, cs, passable, step, mask);
    cellHpaClusterCosts(G, w, h, cs, sy * w + sx, mask, d);
    for (size_t i = 0; i < fromS.size(); ++i) fromS[i] = localCost(cs, d, G.nodes[size_t(cs)][i]);
    cellHpaClusterMask(G, w, h, cg, passable, step, mask);
    cellHpaClusterCosts(G, w, h, cg, gy * w + gx, mask, d);
    for (size_t i = 0; i < toT.size(); ++i) toT[i] = localCost(cg, d, G.nodes[size_t(cg)][i]);

    std::vector<uint32_t> gc(size_t(N) + 2, kInf);
    std::vector<int32_t> par(size_t(N) + 2, -1);
    struct QN { uint32_t f, hh; int32_t id; };
    auto cmp = [](const QN& a, const QN& b) {
        if (a.f != b.f) return a.f > b.f;
        if (a.hh != b.hh) return a.hh > b.hh;
        return a.id > b.id;
    };
    SearchFrontier<QN, decltype(cmp)> open(cmp);
    auto heur = [&](int32_t id) { const int c = cellOf(id); return cell_hpa_detail::octile(c % w, c / w, gx, gy); };
    auto relax = [&](int32_t from, int32_t to, uint32_t cost) {
        if (cost == kInf) return;
        const uint32_t ng = gc[size_t(from)] + cost;
        if (ng >= gc[size_t(to)]) return;
        gc[size_t(to)] = ng; par[size_t(to)] = from;
        const uint32_t hh = heur(to);
        open.push({ng + hh, hh, to});
    };
    gc[size_t(S)] = 0;
    open.push({heur(S), heur(S), S});
    bool found = false;
    runBestFirstSearch(open, [&](const QN& cur) {
        if (cur.f != gc[size_t(cur.id)] + cur.hh) return SearchStep::Skip;
        if (cur.id == T) { found = true; return SearchStep::Stop; }
        return SearchStep::Expand;
    }, [&](const QN& cur, auto&) {
        if (cur.id == S) {
            for (size_t i = 0; i < fromS.size(); ++i) relax(S, base[size_t(cs)] + int32_t(i), fromS[i]);
            return;
        }
        const int cell = cellOf(cur.id), c = clusterOf(cell);
        const size_t li = size_t(cur.id - base[size_t(c)]), kk = G.nodes[size_t(c)].size();
        for (size_t j = 0; j < kk; ++j) if (j != li) relax(cur.id, base[size_t(c)] + int32_t(j), G.dist[size_t(c)][li * kk + j]);
        for (int32_t across : G.partners[size_t(c)][li]) {
            const int32_t o = idOf(across);
            if (o >= 0) relax(cur.id, o, (across % w != cell % w && across / w != cell / w) ? 14u : 10u);
        }
        if (c == cg) relax(cur.id, T, toT[li]);
    });
    if (!found) return false;
    way.clear();
    for (int32_t id = T; id != -1; id = par[size_t(id)]) way.push_back(cellOf(id));
    std::reverse(way.begin(), way.end());
    return true;
}

} // namespace aiverse::nav
