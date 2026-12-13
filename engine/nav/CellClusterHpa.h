// HPA* over a cell grid cut into arbitrary rectangular clusters with a caller-defined neighbourhood (NAV). Moved from
// engine/game (MapHpaSphere.cpp: HPA* on cube-sphere bodies, whose clusters are face tiles joined across face seams);
// results are bit-identical (golden test nav_path_search_migration_golden, sphere hashes).
//
// Topology (static): clusters are rects of a W-wide cell grid, tagged with a component ("body": clusters of different
// bodies never connect). cellClusterTopoBorders finds every orthogonal step between two clusters through the
// caller's neighbour function (dir 0..3: +x, -x, +y, -y), so wrapped / stitched grids work (seams in any direction).
// Graph (per path layer): entrances are runs of consecutive border pairs (same side, adjacent positions) that can
// step across both ways; a short run keeps its middle, a long one (>= 6) both ends. Intra-cluster costs: Dijkstra
// with 8 neighbours (10 straight / 14 diagonal, dir >= 4 is diagonal) under the caller's step rule. Rebuilt per
// dirty cluster with the borders of the cluster and the clusters on their other side.
#pragma once
#include <algorithm>
#include <climits>
#include <cstdint>
#include <utility>
#include <vector>
#include "engine/nav/BestFirstSearch.h"

namespace aiverse::nav {

struct CellClusterTopo {
    static constexpr int kC = 16;
    struct Cluster { int body = 0, gx0 = 0, gy0 = 0, cw = 0, ch = 0; std::vector<int32_t> borders; };
    struct Border {                          // clusters a < b; (cell in a, cell in b) ordered along a's sides
        int32_t a = 0, b = 0;
        std::vector<std::pair<int32_t, int32_t>> pairs;
        std::vector<int32_t> keys;           // side * kC + position along the side (runs = consecutive keys)
    };
    std::vector<int32_t> clusterOfCell;      // per grid cell, -1 void
    std::vector<Cluster> clusters;
    std::vector<Border> borders;
    std::vector<int32_t> bodyFirst;          // per body: first cluster id, + total at the end
};

// Borders of a topology whose clusters and clusterOfCell are filled. neighbor4(cell, dir) -> cell or -1.
template <class Neighbor4>
void cellClusterTopoBorders(CellClusterTopo& T, int W, Neighbor4&& neighbor4) {
    const int k = CellClusterTopo::kC;
    // every orthogonal step between two clusters, recorded once from the lower cluster id
    std::vector<std::pair<std::pair<int32_t, int32_t>, std::pair<int32_t, std::pair<int32_t, int32_t>>>> raw;  // ((a,b),(key,(ca,cb)))
    for (int32_t a = 0; a < int32_t(T.clusters.size()); ++a) {
        const auto& c = T.clusters[size_t(a)];
        for (int y = 0; y < c.ch; ++y)
            for (int x = 0; x < c.cw; ++x) {
                const bool edgeX0 = x == 0, edgeX1 = x == c.cw - 1, edgeY0 = y == 0, edgeY1 = y == c.ch - 1;
                if (!edgeX0 && !edgeX1 && !edgeY0 && !edgeY1) continue;
                const int cell = (c.gy0 + y) * W + c.gx0 + x;
                for (int dir = 0; dir < 4; ++dir) {
                    const int n = neighbor4(cell, dir);
                    if (n < 0) continue;
                    const int32_t b = T.clusterOfCell[size_t(n)];
                    if (b <= a) continue;   // same cluster, or recorded from b
                    const int32_t key = dir * k + (dir < 2 ? y : x);   // side of a, position along it
                    raw.push_back({{a, b}, {key, {cell, n}}});
                }
            }
    }
    std::sort(raw.begin(), raw.end());
    for (auto& r : raw) {
        if (T.borders.empty() || T.borders.back().a != r.first.first || T.borders.back().b != r.first.second) {
            CellClusterTopo::Border bd; bd.a = r.first.first; bd.b = r.first.second;
            T.borders.push_back(bd);
            T.clusters[size_t(bd.a)].borders.push_back(int32_t(T.borders.size() - 1));
            T.clusters[size_t(bd.b)].borders.push_back(int32_t(T.borders.size() - 1));
        }
        T.borders.back().keys.push_back(r.second.first);
        T.borders.back().pairs.push_back(r.second.second);
    }
}

struct CellClusterHpaGraph {
    uint8_t layer = 0;
    bool anyDirty = true;
    std::vector<uint8_t> dirty;                                   // per cluster
    std::vector<std::vector<std::pair<int32_t, int32_t>>> trans;  // per border: chosen entrance pairs
    std::vector<std::vector<int32_t>> nodes;                      // per cluster: sorted entrance cells
    std::vector<std::vector<std::vector<int32_t>>> partners;      // per cluster, per node: cells across
    std::vector<std::vector<uint32_t>> dist;                      // per cluster: k*k intra costs
    void init(const CellClusterTopo& T, uint8_t pathLayer) {
        layer = pathLayer;
        const size_t n = T.clusters.size();
        dirty.assign(n, 1); anyDirty = true;
        trans.assign(T.borders.size(), {});
        nodes.assign(n, {}); partners.assign(n, {}); dist.assign(n, {});
    }
};

// Entrances on border bi. cross(a, b): cells a and b can step into each other (both ways).
template <class Cross>
void cellClusterHpaBorder(CellClusterHpaGraph& G, const CellClusterTopo& T, int bi, Cross&& cross) {
    const auto& B = T.borders[size_t(bi)];
    auto& out = G.trans[size_t(bi)];
    out.clear();
    size_t runStart = SIZE_MAX;
    for (size_t i = 0; i <= B.pairs.size(); ++i) {
        const bool good = i < B.pairs.size() && cross(B.pairs[i].first, B.pairs[i].second);
        const bool contiguous = runStart != SIZE_MAX && i < B.pairs.size() && B.keys[i] == B.keys[i - 1] + 1 && B.keys[i] / CellClusterTopo::kC == B.keys[i - 1] / CellClusterTopo::kC;
        if (runStart != SIZE_MAX && (!good || !contiguous)) {
            const size_t r0 = runStart, r1 = i - 1;
            if (r1 - r0 + 1 >= 6) { out.push_back(B.pairs[r0]); out.push_back(B.pairs[r1]); }
            else out.push_back(B.pairs[(r0 + r1) / 2]);
            runStart = SIZE_MAX;
        }
        if (good && runStart == SIZE_MAX) runStart = i;
    }
}

// Dijkstra from src inside cluster c (local indices). neighbor(cell, k) for k in 0..7; canMove(cell, k).
template <class Neighbor, class CanMove>
void cellClusterCosts(const CellClusterTopo& T, int W, int c, int src, Neighbor&& neighbor, CanMove&& canMove, std::vector<uint32_t>& d) {
    const auto& C = T.clusters[size_t(c)];
    d.assign(size_t(C.cw * C.ch), UINT32_MAX);
    auto local = [&](int cell) { return (cell / W - C.gy0) * C.cw + (cell % W - C.gx0); };
    using QE = std::pair<uint32_t, int>;
    SearchFrontier<QE> q;
    d[size_t(local(src))] = 0;
    q.push({0, src});
    runBestFirstSearch(q, [&](const QE& e) { return e.first != d[size_t(local(e.second))] ? SearchStep::Skip : SearchStep::Expand; },
                       [&](const QE& e, auto&) {
        const auto [dc, cell] = e;
        for (int k = 0; k < 8; ++k) {
            const int n = neighbor(cell, k);
            if (n < 0 || T.clusterOfCell[size_t(n)] != c || !canMove(cell, k)) continue;
            const uint32_t nd = dc + (k >= 4 ? 14u : 10u);
            uint32_t& dn = d[size_t(local(n))];
            if (nd < dn) { dn = nd; q.push({nd, n}); }
        }
    });
}

template <class Neighbor, class CanMove>
void cellClusterHpaCluster(CellClusterHpaGraph& G, const CellClusterTopo& T, int W, int c, Neighbor&& neighbor, CanMove&& canMove) {
    const auto& C = T.clusters[size_t(c)];
    std::vector<std::pair<int32_t, int32_t>> links;
    for (int32_t bi : C.borders) {
        const auto& B = T.borders[size_t(bi)];
        for (auto& t : G.trans[size_t(bi)]) links.push_back(B.a == c ? t : std::pair<int32_t, int32_t>{t.second, t.first});
    }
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
    std::vector<uint32_t> d;
    for (size_t i = 0; i < k; ++i) {
        cellClusterCosts(T, W, c, nodes[i], neighbor, canMove, d);
        for (size_t j = 0; j < k; ++j) dist[i * k + j] = d[size_t((nodes[j] / W - C.gy0) * C.cw + (nodes[j] % W - C.gx0))];
    }
}

// Rebuilds dirty clusters of active bodies (inactive ones stay dirty). active(body) -> bool.
template <class Active, class Cross, class Neighbor, class CanMove>
void cellClusterHpaRefresh(CellClusterHpaGraph& G, const CellClusterTopo& T, int W, Active&& active, Cross&& cross, Neighbor&& neighbor, CanMove&& canMove) {
    if (!G.anyDirty) return;
    G.anyDirty = false;
    const size_t n = T.clusters.size();
    std::vector<uint8_t> act(T.bodyFirst.empty() ? 0 : T.bodyFirst.size() - 1);
    for (size_t b = 0; b < act.size(); ++b) act[b] = active(int(b));
    std::vector<uint8_t> rebuild(n, 0), borderDone(T.borders.size(), 0);
    for (size_t c = 0; c < n; ++c) {
        if (!G.dirty[c]) continue;
        if (!act[size_t(T.clusters[c].body)]) { G.anyDirty = true; continue; }   // stays dirty
        G.dirty[c] = 0;
        rebuild[c] = 1;
        for (int32_t bi : T.clusters[c].borders) {
            if (!borderDone[size_t(bi)]) { cellClusterHpaBorder(G, T, bi, cross); borderDone[size_t(bi)] = 1; }
            const auto& B = T.borders[size_t(bi)];
            rebuild[size_t(B.a)] = rebuild[size_t(B.b)] = 1;
        }
    }
    for (size_t c = 0; c < n; ++c) if (rebuild[c]) cellClusterHpaCluster(G, T, W, int(c), neighbor, canMove);
}

// Abstract route sc -> gc over a refreshed graph: start cell, entrance cells..., goal cell. False when start and goal
// share a cluster, lie in different bodies or void, or no route exists. heur(cell) -> uint32_t admissible estimate.
template <class Neighbor, class CanMove, class Heur>
bool cellClusterHpaRoute(const CellClusterHpaGraph& G, const CellClusterTopo& T, int W, int sc, int gc, Neighbor&& neighbor, CanMove&& canMove, Heur&& heurCell, std::vector<int>& way) {
    constexpr uint32_t kInf = UINT32_MAX;
    const int cs = T.clusterOfCell[size_t(sc)], cg = T.clusterOfCell[size_t(gc)];
    if (cs < 0 || cg < 0 || cs == cg || T.clusters[size_t(cs)].body != T.clusters[size_t(cg)].body) return false;
    const int body = T.clusters[size_t(cs)].body;
    const int c0 = T.bodyFirst[size_t(body)], c1 = T.bodyFirst[size_t(body) + 1];   // clusters of this body
    // abstract ids: per-cluster bases (this body only) + entrance index; start / goal last
    std::vector<int32_t> base(size_t(c1 - c0) + 1, 0);
    for (int c = c0; c < c1; ++c) base[size_t(c - c0) + 1] = base[size_t(c - c0)] + int32_t(G.nodes[size_t(c)].size());
    const int32_t NN = base.back(), S = NN, Tg = NN + 1;
    auto idOf = [&](int cell) {
        const int c = T.clusterOfCell[size_t(cell)];
        if (c < c0 || c >= c1) return -1;
        auto& nd = G.nodes[size_t(c)];
        auto it = std::lower_bound(nd.begin(), nd.end(), cell);
        return it != nd.end() && *it == cell ? base[size_t(c - c0)] + int32_t(it - nd.begin()) : -1;
    };
    auto clusterOfId = [&](int32_t id) { return c0 + int(std::upper_bound(base.begin(), base.end(), id) - base.begin()) - 1; };
    auto cellOf = [&](int32_t id) {
        if (id == S) return sc;
        if (id == Tg) return gc;
        const int c = clusterOfId(id);
        return int(G.nodes[size_t(c)][size_t(id - base[size_t(c - c0)])]);
    };
    auto localCost = [&](int c, const std::vector<uint32_t>& dd, int cell) {
        const auto& C = T.clusters[size_t(c)];
        return dd[size_t((cell / W - C.gy0) * C.cw + (cell % W - C.gx0))];
    };
    std::vector<uint32_t> d, fromS(G.nodes[size_t(cs)].size()), toT(G.nodes[size_t(cg)].size());
    cellClusterCosts(T, W, cs, sc, neighbor, canMove, d);
    for (size_t i = 0; i < fromS.size(); ++i) fromS[i] = localCost(cs, d, G.nodes[size_t(cs)][i]);
    cellClusterCosts(T, W, cg, gc, neighbor, canMove, d);
    for (size_t i = 0; i < toT.size(); ++i) toT[i] = localCost(cg, d, G.nodes[size_t(cg)][i]);

    std::vector<uint32_t> gcost(size_t(NN) + 2, kInf);
    std::vector<int32_t> par(size_t(NN) + 2, -1);
    struct QN { uint32_t f, hh; int32_t id; };
    auto cmp = [](const QN& a, const QN& b) {
        if (a.f != b.f) return a.f > b.f;
        if (a.hh != b.hh) return a.hh > b.hh;
        return a.id > b.id;
    };
    SearchFrontier<QN, decltype(cmp)> open(cmp);
    auto heur = [&](int32_t id) { return uint32_t(heurCell(cellOf(id))); };
    auto relax = [&](int32_t from, int32_t to, uint32_t cost) {
        if (cost == kInf) return;
        const uint32_t ng = gcost[size_t(from)] + cost;
        if (ng >= gcost[size_t(to)]) return;
        gcost[size_t(to)] = ng; par[size_t(to)] = from;
        const uint32_t hh = heur(to);
        open.push({ng + hh, hh, to});
    };
    gcost[size_t(S)] = 0;
    open.push({heur(S), heur(S), S});
    bool found = false;
    runBestFirstSearch(open, [&](const QN& cur) {
        if (cur.f != gcost[size_t(cur.id)] + cur.hh) return SearchStep::Skip;
        if (cur.id == Tg) { found = true; return SearchStep::Stop; }
        return SearchStep::Expand;
    }, [&](const QN& cur, auto&) {
        if (cur.id == S) {
            for (size_t i = 0; i < fromS.size(); ++i) relax(S, base[size_t(cs - c0)] + int32_t(i), fromS[i]);
            return;
        }
        const int c = clusterOfId(cur.id);
        const size_t li = size_t(cur.id - base[size_t(c - c0)]), kk = G.nodes[size_t(c)].size();
        for (size_t j = 0; j < kk; ++j) if (j != li) relax(cur.id, base[size_t(c - c0)] + int32_t(j), G.dist[size_t(c)][li * kk + j]);
        for (int32_t across : G.partners[size_t(c)][li]) {
            const int32_t o = idOf(across);
            if (o >= 0) relax(cur.id, o, 10u);   // entrance pairs are orthogonal steps
        }
        if (c == cg) relax(cur.id, Tg, toT[li]);
    });
    if (!found) return false;
    way.clear();
    for (int32_t id = Tg; id != -1; id = par[size_t(id)]) way.push_back(cellOf(id));
    std::reverse(way.begin(), way.end());
    return true;
}

// FNV-1a digest of a graph's entrances, partners and costs (determinism checks).
inline uint64_t cellClusterHpaDigest(const CellClusterHpaGraph& G) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (size_t c = 0; c < G.nodes.size(); ++c) {
        mix(G.nodes[c].size());
        for (size_t i = 0; i < G.nodes[c].size(); ++i) {
            mix(uint64_t(G.nodes[c][i]));
            for (int32_t p : G.partners[c][i]) mix(uint64_t(p) + 7);
        }
        for (uint32_t d : G.dist[c]) mix(d);
    }
    return h;
}

} // namespace aiverse::nav
