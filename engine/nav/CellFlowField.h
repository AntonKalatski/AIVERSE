// Flow fields over a cell grid with clusters (NAV). Moved from engine/game (FlowField.cpp: the map grid's flow fields,
// flat and cube-sphere); results are bit-identical (tests `flow` in aiverse_tests).
//
// One integration field per goal area: integer cost to the goal area (10 straight / 14 diagonal, the caller's step
// rules, an optional per-cell penalty) and lazily cached descent directions. Full fields: one backward Dijkstra over
// the whole grid. Hierarchical fields: a resumable reverse Dijkstra over the cluster entrances (an HPA* graph such as
// CellHpaGraph or CellClusterHpaGraph) gives each entrance its cost to the goal (D); a cluster's values come from a
// Dijkstra inside the cluster seeded with its entrances' D, computed only for the clusters asked for. Blocks are
// revalidated against per-cluster change stamps and their seeds, so caching never changes results.
//
// Model M (the caller binds its grid and path layer):
//   int width() const;                                   grid row length (cells are y * width + x)
//   int clusterCount() const; int clusterOf(int cell) const;
//   void clusterRect(int c, int& x0, int& y0, int& cw, int& ch) const;   c < 0: the whole grid
//   int neighbor(int cell, int k) const;                 k in 0..7, -1 none
//   bool stepInto(int v, int u, bool& diag) const;       step v -> u legal (diag: diagonal step)
//   bool stepTo(int cell, int k) const;                  step cell -> neighbour k legal
//   uint32_t penalty(int cell, int clear) const;         extra cost of entering cell (clear > 0 only)
//   CellFlowGraphView graph();                           the entrance graph, brought up to date
//   uint32_t crossCost(int cell, int across) const;      cost of an entrance crossing (10 / 14)
//   uint32_t clusterChanged(int c) const;                grid stamp of cluster c's last change (0: never)
//   uint32_t gridStamp() const;                          current grid stamp
//   void blockBuilt(Token start) / Token workStart()     telemetry around each cluster block build
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>
#include "engine/nav/BestFirstSearch.h"

namespace aiverse::nav {

struct CellFlowField {
    static constexpr uint32_t kInf = 0xFFFFFFFFu;
    // key
    int32_t goal = -1;            // goal cell
    uint8_t radius = 0, layer = 0, clear = 0;   // goal area radius (cells), path layer, clearance class (0 when hier)
    bool hier = false;
    uint32_t stamp = 0;           // grid stamp the field was validated against
    uint32_t lastUse = 0;
    int refs = 0;                 // agents following it this tick (LRU keeps referenced fields)
    std::vector<int32_t> seeds;   // goal area cells (value 0), sorted
    // full field
    bool built = false;
    std::vector<uint32_t> value;
    std::vector<int8_t> dir;      // -2 not computed, -1 none, else neighbour k
    // hierarchical: abstract node ids = per-cluster base + entrance index
    bool dInit = false;
    std::vector<int32_t> base;
    std::vector<uint32_t> D;
    std::vector<uint8_t> settled;
    SearchFrontier<std::pair<uint32_t, int32_t>> heap;   // min (D, id), resumable
    std::vector<int32_t> blockOf;                     // per cluster: block index, -1 none
    std::vector<int32_t> blockCluster;
    std::vector<std::vector<uint32_t>> blockVal;
    std::vector<std::vector<int8_t>> blockDir;
    std::vector<uint64_t> blockSeedHash;
    std::vector<uint32_t> blockStamp, blockBuilt;     // validated at field stamp / built at grid stamp
    size_t bytes() const {
        size_t b = sizeof(CellFlowField) + value.capacity() * 4 + dir.capacity() + base.capacity() * 4 + D.capacity() * 4 + settled.capacity() +
                   heap.capacity() * 8 + blockOf.capacity() * 4 + blockCluster.capacity() * 4 + seeds.capacity() * 4 + blockSeedHash.capacity() * 8 +
                   (blockStamp.capacity() + blockBuilt.capacity()) * 4;
        for (auto& v : blockVal) b += v.capacity() * 4 + sizeof(v);
        for (auto& d : blockDir) b += d.capacity() + sizeof(d);
        return b;
    }
};

struct CellFlowGraphView {
    const std::vector<std::vector<int32_t>>* nodes = nullptr;
    const std::vector<std::vector<std::vector<int32_t>>>* partners = nullptr;
    const std::vector<std::vector<uint32_t>>* dist = nullptr;
};

template <class M>
int cellFlowLocalIndex(const M& m, int c, int cell) {
    int x0, y0, cw, ch;
    m.clusterRect(c, x0, y0, cw, ch);
    const int w = m.width();
    return (cell / w - y0) * cw + (cell % w - x0);
}

// Backward Dijkstra: val[cell] = cheapest cost of walking from cell to a seed (seed value + 10/14 per step, + the
// model's penalty of each entered cell when clear > 0), only through cells of cluster c (c < 0: the whole grid).
template <class M>
void cellFlowLocal(const M& m, int c, const std::vector<std::pair<int32_t, uint32_t>>& seeds, int clear, std::vector<uint32_t>& val) {
    constexpr uint32_t kInf = CellFlowField::kInf;
    const int w = m.width();
    int x0, y0, cw, ch;
    m.clusterRect(c, x0, y0, cw, ch);
    val.assign(size_t(cw) * size_t(ch), kInf);
    auto inR = [&](int cell) { const int x = cell % w - x0, y = cell / w - y0; return cell >= 0 && x >= 0 && y >= 0 && x < cw && y < ch; };
    auto li = [&](int cell) { return size_t((cell / w - y0) * cw + (cell % w - x0)); };
    std::vector<std::pair<size_t, uint32_t>> local;
    for (auto& [cell, d] : seeds) if (inR(cell)) local.push_back({li(cell), d});
    auto cellOf = [&](size_t l) { return int((int(l) / cw + y0) * w + (int(l) % cw + x0)); };
    integerDijkstra<size_t>(val, local, [&](size_t lu, auto&& visit) {
        const int u = cellOf(lu);
        const uint32_t pen = clear > 0 ? m.penalty(u, clear) : 0u;
        for (int k = 0; k < 8; ++k) {
            const int v = m.neighbor(u, k);
            if (v < 0 || !inR(v)) continue;
            bool diag = false;
            if (!m.stepInto(v, u, diag)) continue;
            visit(li(v), (diag ? 14u : 10u) + pen);
        }
    });
}

// Abstract level: D[node] = cost from an entrance to the goal area. Seeded from the goal clusters, then a Dijkstra
// over the entrance graph that runs only as far as the clusters asked for need (resumable).
template <class M>
void cellFlowComputeD(M& m, CellFlowField& f) {
    constexpr uint32_t kInf = CellFlowField::kInf;
    const CellFlowGraphView gv = m.graph();
    const int nc = m.clusterCount();
    f.base.assign(size_t(nc) + 1, 0);
    for (int c = 0; c < nc; ++c) f.base[size_t(c) + 1] = f.base[size_t(c)] + int32_t((*gv.nodes)[size_t(c)].size());
    const size_t N = size_t(f.base.back());
    f.D.assign(N, kInf);
    f.settled.assign(N, 0);
    f.heap.clear();
    if (int(f.blockOf.size()) != nc) {
        f.blockOf.assign(size_t(nc), -1);
        f.blockCluster.clear(); f.blockVal.clear(); f.blockDir.clear(); f.blockSeedHash.clear(); f.blockStamp.clear(); f.blockBuilt.clear();
    }
    std::vector<int> goalClusters;
    for (int32_t s : f.seeds) goalClusters.push_back(m.clusterOf(s));
    std::sort(goalClusters.begin(), goalClusters.end());
    goalClusters.erase(std::unique(goalClusters.begin(), goalClusters.end()), goalClusters.end());
    std::vector<uint32_t> val;
    for (int c : goalClusters) {
        if (c < 0) continue;
        std::vector<std::pair<int32_t, uint32_t>> sd;
        for (int32_t s : f.seeds) if (m.clusterOf(s) == c) sd.push_back({s, 0u});
        cellFlowLocal(m, c, sd, 0, val);
        const auto& nodes = (*gv.nodes)[size_t(c)];
        for (size_t i = 0; i < nodes.size(); ++i) {
            const uint32_t d = val[size_t(cellFlowLocalIndex(m, c, nodes[i]))];
            const int32_t id = f.base[size_t(c)] + int32_t(i);
            if (d < f.D[size_t(id)]) { f.D[size_t(id)] = d; f.heap.push({d, id}); }
        }
    }
    f.dInit = true;
}

// Runs the abstract Dijkstra until every entrance of cluster c is settled.
template <class M>
void cellFlowEnsureCluster(M& m, CellFlowField& f, int c) {
    constexpr uint32_t kInf = CellFlowField::kInf;
    if (!f.dInit) cellFlowComputeD(m, f);
    const CellFlowGraphView gv = m.graph();
    const auto& nodes = *gv.nodes;
    int pending = 0;
    for (size_t i = 0; i < nodes[size_t(c)].size(); ++i) pending += !f.settled[size_t(f.base[size_t(c)]) + i];
    auto relax = [&](int32_t id, uint32_t d) {
        if (d >= f.D[size_t(id)]) return;
        f.D[size_t(id)] = d;
        f.heap.push({d, id});
    };
    using QE = std::pair<uint32_t, int32_t>;
    runBestFirstSearchWhile(f.heap, [&] { return pending > 0; }, [&](const QE& e) {
        if (f.settled[size_t(e.second)] || e.first != f.D[size_t(e.second)]) return SearchStep::Skip;
        f.settled[size_t(e.second)] = 1;
        return SearchStep::Expand;
    }, [&](const QE& e, auto&) {
        const auto [d, id] = e;
        const int cc = int(std::upper_bound(f.base.begin(), f.base.end(), id) - f.base.begin()) - 1;
        const size_t li = size_t(id - f.base[size_t(cc)]), kk = nodes[size_t(cc)].size();
        if (cc == c) --pending;
        const auto& dist = (*gv.dist)[size_t(cc)];
        for (size_t j = 0; j < kk; ++j) {
            if (j == li) continue;
            const uint32_t cost = dist[j * kk + li];   // from entrance j to this one
            if (cost != kInf) relax(f.base[size_t(cc)] + int32_t(j), d + cost);
        }
        const int cell = nodes[size_t(cc)][li];
        for (int32_t across : (*gv.partners)[size_t(cc)][li]) {
            const int oc = m.clusterOf(across);
            if (oc < 0) continue;
            const auto& on = nodes[size_t(oc)];
            auto it = std::lower_bound(on.begin(), on.end(), across);
            if (it == on.end() || *it != across) continue;
            relax(f.base[size_t(oc)] + int32_t(it - on.begin()), d + m.crossCost(cell, across));
        }
    });
}

// Values of cluster c: Dijkstra inside the cluster seeded with its entrances' D and the goal cells it holds.
// Recomputed only when its seeds or its cells changed. Returns the block index.
template <class M>
int cellFlowBlock(M& m, CellFlowField& f, int c) {
    constexpr uint32_t kInf = CellFlowField::kInf;
    const int w = m.width();
    int b = f.blockOf.empty() ? -1 : f.blockOf[size_t(c)];
    if (b >= 0 && f.blockStamp[size_t(b)] == f.stamp && f.dInit) return b;
    cellFlowEnsureCluster(m, f, c);
    const CellFlowGraphView gv = m.graph();
    const auto& nodes = (*gv.nodes)[size_t(c)];
    std::vector<std::pair<int32_t, uint32_t>> sd;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const uint32_t d = f.D[size_t(f.base[size_t(c)]) + i];
        if (d != kInf) sd.push_back({nodes[i], d});
    }
    bool goalCluster = false;
    for (int32_t s : f.seeds) if (m.clusterOf(s) == c) { sd.push_back({s, 0u}); goalCluster = true; }
    // Next to the goal: entrances alone can force a detour much longer than the short straight path, so cells on
    // the border with a goal cluster are also seeded with one legal step into it plus that cell's value there.
    if (!goalCluster) {
        std::vector<int> gcs;
        for (int32_t s : f.seeds) gcs.push_back(m.clusterOf(s));
        std::sort(gcs.begin(), gcs.end());
        gcs.erase(std::unique(gcs.begin(), gcs.end()), gcs.end());
        int x0, y0, cw, ch;
        m.clusterRect(c, x0, y0, cw, ch);
        for (int y = y0; y < y0 + ch; ++y)
            for (int x = x0; x < x0 + cw; ++x) {
                if (y != y0 && y != y0 + ch - 1 && x != x0 && x != x0 + cw - 1) continue;   // border cells only
                const int u = y * w + x;
                if (m.clusterOf(u) != c) continue;
                for (int k = 0; k < 8; ++k) {
                    const int v = m.neighbor(u, k);
                    const int vc = m.clusterOf(v);
                    if (vc < 0 || vc == c || !std::binary_search(gcs.begin(), gcs.end(), vc)) continue;
                    bool diag = false;
                    if (!m.stepInto(u, v, diag)) continue;
                    const int gb = cellFlowBlock(m, f, vc);
                    const uint32_t gval = f.blockVal[size_t(gb)][size_t(cellFlowLocalIndex(m, vc, v))];
                    if (gval != kInf) sd.push_back({u, gval + (diag ? 14u : 10u)});
                }
            }
    }
    std::sort(sd.begin(), sd.end());
    uint64_t hash = 1469598103934665603ull;
    for (auto& [cell, d] : sd) { hash = (hash ^ uint64_t(uint32_t(cell))) * 1099511628211ull; hash = (hash ^ d) * 1099511628211ull; }
    if (b >= 0) {
        const uint32_t changed = m.clusterChanged(c);
        if (f.blockSeedHash[size_t(b)] == hash && changed <= f.blockBuilt[size_t(b)]) { f.blockStamp[size_t(b)] = f.stamp; return b; }
    } else {
        b = int(f.blockCluster.size());
        f.blockOf[size_t(c)] = b;
        f.blockCluster.push_back(c);
        f.blockVal.emplace_back(); f.blockDir.emplace_back(); f.blockSeedHash.push_back(0); f.blockStamp.push_back(0); f.blockBuilt.push_back(0);
    }
    const auto workStart = m.workStart();
    cellFlowLocal(m, c, sd, 0, f.blockVal[size_t(b)]);
    f.blockDir[size_t(b)].assign(f.blockVal[size_t(b)].size(), int8_t(-2));
    f.blockSeedHash[size_t(b)] = hash;
    f.blockBuilt[size_t(b)] = m.gridStamp();
    f.blockStamp[size_t(b)] = f.stamp;
    m.blockBuilt(workStart);
    return b;
}

// Descent from a cell with value v: the legal neighbour strictly downhill with the least value + step + penalty
// (values are integers, so the descent always ends in the goal area). valueOf(cell) -> uint32_t. -1: none.
template <class M, class ValueOf>
int cellFlowDescent(const M& m, int cell, uint32_t v, int clear, ValueOf&& valueOf) {
    int best = -1;
    uint64_t bestCost = UINT64_MAX;
    for (int k = 0; k < 8; ++k) {
        const int n = m.neighbor(cell, k);
        if (n < 0 || !m.stepTo(cell, k)) continue;
        const uint32_t vn = valueOf(n);
        if (vn >= v) continue;
        const uint32_t pen = clear > 0 ? m.penalty(n, clear) : 0u;
        const uint64_t cost = uint64_t(vn) + (k >= 4 ? 14u : 10u) + pen;
        if (cost < bestCost) { bestCost = cost; best = k; }
    }
    return best;
}

} // namespace aiverse::nav
