// Searches over cell grids whose step rules belong to the caller (NAV): the engine's map grid (flat maps and
// cube-sphere planets: cliff levels, ramps, clearance, soft cells, face seams) runs its paths through these.
// Moved from engine/game (MapGrid::astarCells / astarSphere / clusterCostsMasked); results are bit-identical
// (golden test nav_path_search_migration_golden).
//  - cellAStar / CellAStarQuery (resumable, settle budget per step): A* with caller steps and heuristic, ties (f, h, cell), stamped scratch reused across searches; on a
//    budget hit or no path it returns the cell with the lowest heuristic seen (closest reachable).
//  - cellClusterMask / cellMaskDijkstra: Dijkstra inside a rectangle of cells over a per-cell 8-neighbour move mask
//    (HPA* intra-cluster costs), 10 straight / 14 diagonal.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>
#include "engine/nav/BestFirstSearch.h"

namespace aiverse::nav {

inline constexpr int kCellDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
inline constexpr int kCellDy[8] = {0, 0, 1, -1, 1, -1, 1, -1};

// Stamped search state for repeated searches over the same cell count (no clears between searches).
struct CellSearchScratch {
    std::vector<uint32_t> g, stamp;
    std::vector<int32_t> parent;
    uint32_t search = 0;
    void begin(size_t cells) {
        if (g.size() != cells) { g.assign(cells, 0); stamp.assign(cells, 0); parent.assign(cells, -1); }
        ++search;
    }
};

// Resumable cellAStar: begin once, then step(budget, ...) settles at most `budget` nodes per call (stale entries are
// free) until done; the pops, the path and the closest-cell fallback are those of cellAStar (which is begin + one
// unbounded step). The scratch must not be used by another search until this one is done. heur / steps as cellAStar.
class CellAStarQuery {
    struct Node { uint32_t f, hh; int32_t idx; };
    struct After {
        bool operator()(const Node& a, const Node& b) const {   // min-heap on (f, h, idx): fully deterministic
            if (a.f != b.f) return a.f > b.f;
            if (a.hh != b.hh) return a.hh > b.hh;
            return a.idx > b.idx;
        }
    };
    CellSearchScratch* s_ = nullptr;
    SearchFrontier<Node, After> open_;
    int start_ = 0, goal_ = 0, best_ = 0;
    uint32_t bestH_ = 0;
    size_t maxNodes_ = 0, settled_ = 0;
    bool found_ = false, done_ = true;
public:
    template <class Heur>
    void begin(CellSearchScratch& s, size_t cellCount, int start, int goal, int maxNodes, Heur&& heur) {
        s_ = &s; open_.clear();
        start_ = start; goal_ = goal; maxNodes_ = size_t(std::max(maxNodes, 0)); settled_ = 0; found_ = false; done_ = false;
        s.begin(cellCount);
        const uint32_t hs = uint32_t(heur(start));
        s.stamp[size_t(start)] = s.search; s.g[size_t(start)] = 0; s.parent[size_t(start)] = -1;
        open_.push({hs, hs, start});
        best_ = start; bestH_ = hs;
    }
    // true when the search is done (goal reached, budget of maxNodes spent or nothing left).
    template <class Heur, class Steps>
    bool step(size_t budget, Heur&& heur, Steps&& steps) {
        CellSearchScratch& s = *s_;
        size_t used = 0;
        while (!done_ && used < budget) {
            if (open_.empty() || settled_ >= maxNodes_) { done_ = true; break; }
            const Node cur = open_.pop();
            if (cur.f != s.g[size_t(cur.idx)] + cur.hh) continue;   // stale entry
            ++settled_; ++used;
            if (cur.idx == goal_) { best_ = cur.idx; found_ = true; done_ = true; break; }
            if (cur.hh < bestH_) { bestH_ = cur.hh; best_ = cur.idx; }
            const uint32_t g = s.g[size_t(cur.idx)];
            steps(int(cur.idx), [&](int ni, uint32_t stepCost) {
                const uint32_t ng = g + stepCost;
                if (s.stamp[size_t(ni)] == s.search && s.g[size_t(ni)] <= ng) return;
                s.stamp[size_t(ni)] = s.search; s.g[size_t(ni)] = ng; s.parent[size_t(ni)] = cur.idx;
                const uint32_t hh = uint32_t(heur(ni));
                open_.push({ng + hh, hh, ni});
            });
        }
        if (!done_ && (open_.empty() || settled_ >= maxNodes_)) done_ = true;
        return done_;
    }
    bool done() const { return done_; }
    bool found() const { return found_; }
    size_t settled() const { return settled_; }
    // Appends start .. goal (or .. the closest cell) to `cells`; true when the goal was reached.
    bool result(std::vector<int>& cells) const {
        const size_t first = cells.size();
        for (int c = best_; c != -1; c = s_->parent[size_t(c)]) cells.push_back(c);
        std::reverse(cells.begin() + std::ptrdiff_t(first), cells.end());
        return found_;
    }
};

// heur(cell) -> uint32; steps(cell, relax) calls relax(neighbour, step cost) in the caller's fixed order.
// Appends start .. goal (or .. the closest cell) to `cells`; true when the goal was reached.
template <class Heur, class Steps>
bool cellAStar(CellSearchScratch& s, size_t cellCount, int start, int goal, int maxNodes, Heur&& heur, Steps&& steps, std::vector<int>& cells) {
    CellAStarQuery q;
    q.begin(s, cellCount, start, goal, maxNodes, heur);
    q.step(SIZE_MAX, heur, steps);
    return q.result(cells);
}

// Move mask of the cells in [x0, x1) x [y0, y1): bit n = the 8-neighbour step n stays inside and step() allows it;
// cells with !passable(x, y) get 0.
template <class Passable, class Step>
void cellClusterMask(int x0, int y0, int x1, int y1, Passable&& passable, Step&& step, std::vector<uint8_t>& mask) {
    const int cwid = x1 - x0;
    mask.assign(size_t(cwid * (y1 - y0)), 0);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            if (!passable(x, y)) continue;
            uint8_t m = 0;
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kCellDx[n], ny = y + kCellDy[n];
                if (nx >= x0 && ny >= y0 && nx < x1 && ny < y1 && step(x, y, nx, ny)) m = uint8_t(m | (1 << n));
            }
            mask[size_t((y - y0) * cwid + (x - x0))] = m;
        }
}

// Dijkstra from local cell `src` over a move mask of width cwid and `rows` rows: d = 10 / 14 step costs
// (UINT32_MAX unreachable).
inline void cellMaskDijkstra(const std::vector<uint8_t>& mask, int cwid, int rows, int src, std::vector<uint32_t>& d) {
    d.assign(size_t(cwid * rows), UINT32_MAX);
    using QE = std::pair<uint32_t, int>;
    SearchFrontier<QE> q;
    d[size_t(src)] = 0;
    q.push({0, src});
    runBestFirstSearch(q, [&](const QE& e) { return e.first != d[size_t(e.second)] ? SearchStep::Skip : SearchStep::Expand; },
                       [&](const QE& e, auto&) {
        const auto [dc, li] = e;
        const uint8_t m = mask[size_t(li)];
        for (int n = 0; n < 8; ++n) {
            if (!(m & (1 << n))) continue;
            const uint32_t nd = dc + (n >= 4 ? 14u : 10u);
            const int ni = li + kCellDy[n] * cwid + kCellDx[n];
            if (nd < d[size_t(ni)]) { d[size_t(ni)] = nd; q.push({nd, ni}); }
        }
    });
}

// Caller step rules baked into a table (CSR: per node its steps in the caller's order), e.g. for the GPU twins in
// GpuCellSearch.h.
struct CellStepTable {
    std::vector<uint32_t> first;                  // nodes + 1 offsets into steps
    std::vector<std::array<uint32_t, 2>> steps;   // (to, cost)
    uint32_t nodes() const { return first.empty() ? 0u : uint32_t(first.size() - 1); }
};

// steps(node, relax) calls relax(to, cost) in the caller's order (the same callback cellAStar takes).
template <class Steps>
CellStepTable bakeCellSteps(size_t nodes, Steps&& steps) {
    CellStepTable t;
    t.first.assign(nodes + 1, 0);
    for (size_t v = 0; v < nodes; ++v) {
        t.first[v] = uint32_t(t.steps.size());
        steps(int(v), [&](int to, uint32_t cost) { t.steps.push_back({uint32_t(to), cost}); });
    }
    t.first[nodes] = uint32_t(t.steps.size());
    return t;
}

} // namespace aiverse::nav
