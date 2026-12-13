// Abstract HPA* route graphs as step tables (NAV): the graph cellHpaRoute / cellClusterHpaRoute search, baked so that
// cellAStar (CPU) and GpuCellSearch's Search kernel (GPU, GpuCellSearch.h) run it bit for bit alike. Moved out of
// GpuCellSearch.h so CPU-only code (planet navigation, SphereNavigation.h) can use it without the GPU headers.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include "engine/nav/CellClusterHpa.h"
#include "engine/nav/CellGridSearch.h"
#include "engine/nav/CellHpa.h"

namespace aiverse::nav {

// Abstract route graphs: node ids as in cellHpaRoute / cellClusterHpaRoute (entrances by cluster, start, goal last).
struct CellRouteGraph {
    CellStepTable table;
    std::vector<uint32_t> heur;      // per node
    std::vector<int32_t> cellOf;     // per node
    uint32_t start = 0, goal = 0;
};
// fromS / toT: costs from the start cell to its cluster's entrances and from the goal cluster's entrances to the goal
// (intra-cluster Dijkstra, e.g. Search queries over bakeCellMask).
inline CellRouteGraph bakeCellHpaRoute(const CellHpaGraph& G, int w, int sx, int sy, int gx, int gy, const std::vector<uint32_t>& fromS,
                                       const std::vector<uint32_t>& toT) {
    const int k = CellHpaGraph::kC, nc = G.cw * G.ch;
    const int cs = (sy / k) * G.cw + sx / k, cg = (gy / k) * G.cw + gx / k;
    std::vector<int32_t> base(size_t(nc) + 1, 0);
    for (int c = 0; c < nc; ++c) base[size_t(c) + 1] = base[size_t(c)] + int32_t(G.nodes[size_t(c)].size());
    const int32_t N = base[size_t(nc)], S = N, T = N + 1;
    auto clusterOf = [&](int cell) { return ((cell / w) / k) * G.cw + (cell % w) / k; };
    CellRouteGraph r;
    r.start = uint32_t(S); r.goal = uint32_t(T);
    r.cellOf.resize(size_t(N) + 2);
    for (int c = 0; c < nc; ++c)
        for (size_t i = 0; i < G.nodes[size_t(c)].size(); ++i) r.cellOf[size_t(base[size_t(c)]) + i] = G.nodes[size_t(c)][i];
    r.cellOf[size_t(S)] = sy * w + sx; r.cellOf[size_t(T)] = gy * w + gx;
    for (int32_t cell : r.cellOf) r.heur.push_back(cell_hpa_detail::octile(cell % w, cell / w, gx, gy));
    auto idOf = [&](int cell) {
        const int c = clusterOf(cell);
        auto& nd = G.nodes[size_t(c)];
        auto it = std::lower_bound(nd.begin(), nd.end(), cell);
        return it != nd.end() && *it == cell ? base[size_t(c)] + int32_t(it - nd.begin()) : -1;
    };
    r.table = bakeCellSteps(size_t(N) + 2, [&](int id, auto&& relax) {
        auto add = [&](int32_t to, uint32_t cost) { if (cost != UINT32_MAX) relax(to, cost); };
        if (id == T) return;
        if (id == S) { for (size_t i = 0; i < fromS.size(); ++i) add(base[size_t(cs)] + int32_t(i), fromS[i]); return; }
        const int cell = r.cellOf[size_t(id)], c = clusterOf(cell);
        const size_t li = size_t(id - base[size_t(c)]), kk = G.nodes[size_t(c)].size();
        for (size_t j = 0; j < kk; ++j) if (j != li) add(base[size_t(c)] + int32_t(j), G.dist[size_t(c)][li * kk + j]);
        for (int32_t across : G.partners[size_t(c)][li]) {
            const int32_t o = idOf(across);
            if (o >= 0) add(o, (across % w != cell % w && across / w != cell / w) ? 14u : 10u);
        }
        if (c == cg) add(T, toT[li]);
    });
    return r;
}
// Cube-sphere / stitched variant (cellClusterHpaRoute): heurCell(cell) -> uint32_t, entrance crossings cost
// crossCost(cell, across) (10 in the overload without it, as cellClusterHpaRoute; planet navigation passes the real
// step cost, SphereNavigation.h).
template <class Heur, class CrossCost>
CellRouteGraph bakeClusterHpaRoute(const CellClusterHpaGraph& G, const CellClusterTopo& T, int sc, int gc, Heur&& heurCell,
                                   const std::vector<uint32_t>& fromS, const std::vector<uint32_t>& toT, CrossCost&& crossCost) {
    const int cs = T.clusterOfCell[size_t(sc)], cg = T.clusterOfCell[size_t(gc)];
    const int body = T.clusters[size_t(cs)].body;
    const int c0 = T.bodyFirst[size_t(body)], c1 = T.bodyFirst[size_t(body) + 1];
    std::vector<int32_t> base(size_t(c1 - c0) + 1, 0);
    for (int c = c0; c < c1; ++c) base[size_t(c - c0) + 1] = base[size_t(c - c0)] + int32_t(G.nodes[size_t(c)].size());
    const int32_t NN = base.back(), S = NN, Tg = NN + 1;
    CellRouteGraph r;
    r.start = uint32_t(S); r.goal = uint32_t(Tg);
    r.cellOf.resize(size_t(NN) + 2);
    for (int c = c0; c < c1; ++c)
        for (size_t i = 0; i < G.nodes[size_t(c)].size(); ++i) r.cellOf[size_t(base[size_t(c - c0)]) + i] = G.nodes[size_t(c)][i];
    r.cellOf[size_t(S)] = sc; r.cellOf[size_t(Tg)] = gc;
    for (int32_t cell : r.cellOf) r.heur.push_back(uint32_t(heurCell(cell)));
    auto idOf = [&](int cell) {
        const int c = T.clusterOfCell[size_t(cell)];
        if (c < c0 || c >= c1) return -1;
        auto& nd = G.nodes[size_t(c)];
        auto it = std::lower_bound(nd.begin(), nd.end(), cell);
        return it != nd.end() && *it == cell ? base[size_t(c - c0)] + int32_t(it - nd.begin()) : -1;
    };
    r.table = bakeCellSteps(size_t(NN) + 2, [&](int id, auto&& relax) {
        auto add = [&](int32_t to, uint32_t cost) { if (cost != UINT32_MAX) relax(to, cost); };
        if (id == Tg) return;
        if (id == S) { for (size_t i = 0; i < fromS.size(); ++i) add(base[size_t(cs - c0)] + int32_t(i), fromS[i]); return; }
        const int c = c0 + int(std::upper_bound(base.begin(), base.end(), id) - base.begin()) - 1;
        const size_t li = size_t(id - base[size_t(c - c0)]), kk = G.nodes[size_t(c)].size();
        for (size_t j = 0; j < kk; ++j) if (j != li) add(base[size_t(c - c0)] + int32_t(j), G.dist[size_t(c)][li * kk + j]);
        for (int32_t across : G.partners[size_t(c)][li]) {
            const int32_t o = idOf(across);
            if (o >= 0) add(o, uint32_t(crossCost(int(G.nodes[size_t(c)][li]), int(across))));
        }
        if (c == cg) add(Tg, toT[li]);
    });
    return r;
}
template <class Heur>
CellRouteGraph bakeClusterHpaRoute(const CellClusterHpaGraph& G, const CellClusterTopo& T, int sc, int gc, Heur&& heurCell,
                                   const std::vector<uint32_t>& fromS, const std::vector<uint32_t>& toT) {
    return bakeClusterHpaRoute(G, T, sc, gc, heurCell, fromS, toT, [](int, int) { return 10u; });
}

} // namespace aiverse::nav
