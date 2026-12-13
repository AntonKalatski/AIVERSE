// Planet navigation (NAV stage 3e): A*, HPA*, multi-goal flow fields and great-circle smoothing over a spherical
// cell topology (spatial::SphereCellTopology: the engine's CubeSphereTopology or the icosahedral GeodesicSphere),
// without the map grid. Every search is one of the shared NAV cell searches (CellGridSearch.h cellAStar,
// BestFirstSearch.h integerDijkstra, CellClusterHpa.h borders and entrances, GpuCellSearch.h route graphs) run over a
// step table baked from the topology's CSR (spatial::bakeSphereSteps), so the GPU twins (GpuSphereNavigation.h) are
// the existing step-table kernels and match bit for bit.
//
// Model
//  - Cells: the topology's ids. Per cell a cost class 0..255 (0 blocked, else a multiplier). Default: all 1.
//  - Steps (the "surface"): the topology's neighbours in its own order. u -> v is legal when both cells are open and,
//    on the cube-sphere, a diagonal step also has both side cells open (no corner cutting: the diagonal touches its
//    neighbour only at a corner; geodesic neighbours always share an edge, so there is no such rule there).
//    Cost(u -> v) = (chord(u, v) + 1) * cost[v], chord = spatial::bakeSphereSteps' floor of the exact Q16 chord
//    between the two cell centres. The + 1 makes every step cost an upper bound of the exact chord, which is what
//    keeps the heuristic below admissible with integer costs.
//  - Off-mesh links (GridLinks over cell ids, cost in the same Q16 chord units): enabled links whose two end cells
//    are open are extra steps after the surface steps of their source cell (GridLinks out order).
//  - Heuristic (A*, HPA* route, refinement): base(a, b) = floor(|centre a - centre b|) * minCost (minCost: smallest
//    non-zero cost class in use). Admissible and consistent: a path's cost is at least the sum of its exact chords
//    (each step is floor + 1 >= exact, times a class >= minCost), which is at least the straight chord (triangle
//    inequality in 3D); consistency: floor|u-g| <= floor|u-v| + 1 + floor|v-g|. With links the shared LinkHeuristic
//    (GridLinks.h) over this base. Units: Q16 raw chord, the units of every cost here.
//  - Paths: SpherePath.cells start .. goal (or .. the cell nearest to the goal by heuristic when unreachable /
//    budget hit, cellAStar's fallback), cost = g of the last cell, viaLink[i] = cell i was entered over a link.
//  - HPA*: clusters are connected patches: cube-sphere face tiles (k x k, k <= 16, CellClusterTopo + the shared
//    cellClusterTopoBorders, as on the game's planets), geodesic cells grouped by the coarse geodesic grid of
//    frequency ceil(n / span) (cluster = coarse.cellFromDir(cell centre): a deterministic spherical Voronoi
//    partition), or any caller cluster map. Borders: every surface step between two clusters; entrances: the shared
//    cellClusterHpaBorder run rule (short run: middle pair, run >= 6: both ends); links between clusters become
//    entrance pairs of their own. Intra-cluster costs: Dijkstra inside the cluster with the real step costs.
//    Abstract route: cellAStar over bakeClusterHpaRoute's route graph (the GPU twin's table), then each intra
//    stretch refined with A*. Valid paths, cost >= optimal; unreachable goals are reported unreachable.
//    Edits refresh the graph incrementally: setCellCost(x) dirties the clusters of every cell whose outgoing steps
//    depend on x (x itself, cells stepping into x, cube-sphere diagonals with x as a side cell) and of the end cells
//    of links touching x; setLinkEnabled dirties the clusters of the link's two ends. The refresh recomputes the
//    entrances of every border touching a dirty cluster, the node lists of the clusters on both sides, and the
//    intra-cluster costs of the dirty clusters plus any cluster whose node list changed. The result equals a full
//    rebuild (setCellCosts, setLinks and buildHpa* rebuild in full).
//  - Flow fields: one reverse multi-source Dijkstra over the step table (integerDijkstra); descent = the step to the
//    neighbour strictly downhill with the least value + step cost, first in step order on ties (cellFlowDescent's
//    rule, GpuCellSearch Descent kernel).
//  - Great-circle line of sight: the chord between two cell centres projected from the centre of the sphere is the
//    great-circle arc between them, so the walk samples P_i = A (n - i) + B i (i = 1..n, integer Q16 vectors) and
//    maps each sample with the topology's cellFromDir (exact, GPU twins in engine/spatial). n = floor(chord(A, B) *
//    kSphereLineSamplesPerStep / smallest step chord) + 1 (at most kSphereLineMaxSamples, else not visible). Every
//    new cell must be entered by a legal surface step from the previous one; clear when the walk ends on b.
//    Smoothing: greedy windowed string pulling (stringPullIndices) that keeps a shortcut only when its walk is clear
//    and costs no more than the cell path it replaces, and never spans a vertex entered over a link. The smoothed
//    route's expanded cell walk is a legal cell path whose cost never exceeds the original.
// All values are integers; orders and tie breaks are fixed, so results are identical on every platform.
#pragma once
#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"
#include "engine/nav/BestFirstSearch.h"
#include "engine/nav/CellClusterHpa.h"
#include "engine/nav/CellGridSearch.h"
#include "engine/nav/CellRouteGraph.h"
#include "engine/nav/GridLineOfSight.h"
#include "engine/nav/GridLinks.h"
#include "engine/spatial/SphereTopology.h"

namespace aiverse::nav {

// A Q16 integer (SPATIUM sphere centres, chords) as a Fixed: fromRatio by 2^16 is exact for |v| < 2^47.
inline Fixed sphereQ16(int64_t v) { return Fixed::fromRatio(v, 65536); }

inline constexpr uint32_t kSphereNavNone = 0xffffffffu;
inline constexpr uint32_t kSphereLineSamplesPerStep = 4;
inline constexpr uint32_t kSphereLineMaxSamples = 16383;   // |A (n - i) + B i| < 2^30 per component

// floor(sqrt(v)) for v < 2^62 (exact, bit by bit).
inline uint32_t sphereNavIsqrt(uint64_t v) {
    uint64_t r = 0;
    for (int bit = 31; bit >= 0; --bit) { const uint64_t c = r | (uint64_t(1) << bit); if (c * c <= v) r = c; }
    return uint32_t(r);
}
// floor of the exact distance between two Q16 points (unit-vector raw components, |x| <= 2^17).
inline uint32_t sphereNavChord(const std::array<int32_t, 3>& a, const std::array<int32_t, 3>& b) {
    const int64_t dx = int64_t(a[0]) - b[0], dy = int64_t(a[1]) - b[1], dz = int64_t(a[2]) - b[2];
    return sphereNavIsqrt(uint64_t(dx * dx + dy * dy + dz * dz));
}

struct SpherePath {
    std::vector<int> cells;
    std::vector<uint8_t> viaLink;   // per cell: entered over an off-mesh link
    uint32_t cost = 0;
    bool reached = false;
    size_t settled = 0;
};
struct SphereFlowField {
    static constexpr uint32_t kUnreachable = 0xffffffffu;
    std::vector<int32_t> goals;
    std::vector<uint32_t> value;    // per cell: cost to the nearest goal
};
struct SphereLine {
    bool clear = false;
    int stop = -1;                  // last cell reached
    uint32_t cost = 0, entered = 0, samples = 0;
};
struct SphereRoute {
    std::vector<int> vertices;      // kept cells (great-circle arcs between their centres)
    std::vector<uint8_t> viaLink;   // per vertex: entered over a link (the arc is not walked)
    std::vector<int> cells;         // expanded legal cell walk
    uint32_t cost = 0;
};
struct SpherePose {
    Vec3 dir, heading;              // unit direction from the centre, unit tangent of travel
    size_t segment = 0;
    bool end = false;
};
struct SphereHpaRefresh {           // what the last HPA* graph refresh recomputed
    bool full = false;
    size_t dirtyClusters = 0, borders = 0, costClusters = 0;
};
struct SphereHpaStats {
    size_t clusters = 0, entrances = 0, abstractSettled = 0, refineSettled = 0;
    bool usedHierarchy = false;
};
// The pieces of one HPA* query (GPU twins check each): start -> start-cluster entrances, goal-cluster entrances ->
// goal, the abstract route graph and its result.
struct SphereHpaPlan {
    int startCluster = -1, goalCluster = -1;
    std::vector<uint32_t> fromS, toT;
    CellRouteGraph route;
    std::vector<int> way;           // abstract route: start, entrance cells..., goal
    size_t settled = 0;
    bool found = false;
};

class SphereNavigation {
public:
    // The topology must outlive this object. Links: GridLinks over the topology's cell ids (nodes() == cellCount).
    explicit SphereNavigation(const spatial::SphereCellTopology& topology) : topo_(topology) {
        cube_ = dynamic_cast<const spatial::CubeSphereTopology*>(&topology);
        geo_ = dynamic_cast<const spatial::GeodesicSphere*>(&topology);
        steps_ = spatial::bakeSphereSteps(topology);
        const int n = topology.cellCount();
        centre_.resize(size_t(n));
        for (int c = 0; c < n; ++c) centre_[size_t(c)] = topology.cellCentre(c);
        side_.assign(steps_.to.size(), {-1, -1});
        minStepChord_ = UINT32_MAX;
        for (uint32_t c : steps_.cost) minStepChord_ = std::min(minStepChord_, std::max(c, 1u));
        if (steps_.cost.empty()) minStepChord_ = 1;
        if (cube_) {
            const spatial::CubeSphere& cs = cube_->cubeSphere();
            for (int u = 0; u < n; ++u)
                for (int k = 4; k < 8; ++k) {
                    const int v = cs.neighbor(u, kCellDx[k], kCellDy[k]);
                    if (v < 0) continue;
                    for (uint32_t j = steps_.first[size_t(u)]; j < steps_.first[size_t(u) + 1]; ++j)
                        if (int(steps_.to[j]) == v) side_[j] = {cs.neighbor(u, kCellDx[k], 0), cs.neighbor(u, 0, kCellDy[k])};
                }
        }
        cost_.assign(size_t(n), 1);
        links_ = GridLinks(uint32_t(n), {});
    }

    const spatial::SphereCellTopology& topology() const { return topo_; }
    const spatial::SphereSteps& sphereSteps() const { return steps_; }
    int cellCount() const { return int(centre_.size()); }
    const std::array<int32_t, 3>& centre(int cell) const { return centre_[size_t(cell)]; }
    Vec3 cellDir(int cell) const {
        const auto& c = centre_[size_t(cell)];
        return {sphereQ16(c[0]), sphereQ16(c[1]), sphereQ16(c[2])};
    }
    uint32_t minStepChord() const { return minStepChord_; }
    // Side cells of topology step j (cube-sphere diagonals), else {-1, -1}.
    const std::array<int32_t, 2>& stepSides(uint32_t j) const { return side_[j]; }

    // ---- walkability, costs, links ----
    uint8_t cellCost(int cell) const { return cost_[size_t(cell)]; }
    bool open(int cell) const { return cell >= 0 && cell < cellCount() && cost_[size_t(cell)] != 0; }
    void setCellCost(int cell, uint8_t cost) {
        if (cell < 0 || cell >= cellCount() || cost_[size_t(cell)] == cost) return;
        cost_[size_t(cell)] = cost; dirty_ = true;
        if (!hpa_.clusters.empty() && !hpaFull_) { hpaCells_.push_back(cell); if (hpaCells_.size() > size_t(cellCount()) / 8) hpaFull_ = true; }
    }
    void setCellCosts(std::vector<uint8_t> costs) {
        if (costs.size() != cost_.size()) throw std::invalid_argument("NAV: sphere cost count");
        cost_ = std::move(costs); dirty_ = true; hpaFull_ = true;
    }
    void setLinks(GridLinks links) {
        if (links.nodes() != uint32_t(cellCount())) throw std::invalid_argument("NAV: sphere link node count");
        links_ = std::move(links); dirty_ = true; hpaFull_ = true;
    }
    void setLinkEnabled(uint32_t link, bool on) {
        if (link >= links_.linkCount() || links_.link(link).enabled == on) return;
        links_.setEnabled(link, on); dirty_ = true;
        if (!hpa_.clusters.empty() && !hpaFull_) hpaLinks_.push_back(link);
    }
    const GridLinks& links() const { return links_; }

    // Bakes the step tables (called by every query; explicit call after edits keeps query latency flat).
    void prepare() {
        if (!dirty_) return;
        dirty_ = false;
        const int n = cellCount();
        minCost_ = 255;
        bool any = false;
        for (uint8_t c : cost_) if (c) { minCost_ = std::min(minCost_, c); any = true; }
        if (!any) minCost_ = 1;
        surface_ = bakeCellSteps(size_t(n), [&](int u, auto&& relax) { surfaceSteps(u, relax); });
        table_ = bakeCellSteps(size_t(n), [&](int u, auto&& relax) {
            surfaceSteps(u, relax);
            if (!open(u)) return;
            links_.forOut(uint32_t(u), [&](uint32_t e) {
                const auto& x = links_.edge(e);
                if (links_.enabled(e) && open(int(x.to))) relax(int(x.to), x.cost);
            });
        });
        // reverse table: for every v, its (u, cost) steps u -> v in (u, step) order
        reverse_.first.assign(size_t(n) + 1, 0);
        for (const auto& s : table_.steps) ++reverse_.first[size_t(s[0]) + 1];
        for (int v = 0; v < n; ++v) reverse_.first[size_t(v) + 1] += reverse_.first[size_t(v)];
        reverse_.steps.assign(table_.steps.size(), {0, 0});
        std::vector<uint32_t> fill(reverse_.first.begin(), reverse_.first.end() - 1);
        for (int u = 0; u < n; ++u)
            for (uint32_t j = table_.first[size_t(u)]; j < table_.first[size_t(u) + 1]; ++j)
                reverse_.steps[fill[table_.steps[j][0]]++] = {uint32_t(u), table_.steps[j][1]};
        hpaDirty_ = true;
    }
    const CellStepTable& surfaceTable() { prepare(); return surface_; }   // legal surface steps
    const CellStepTable& stepTable() { prepare(); return table_; }        // surface steps + enabled links
    const CellStepTable& reverseTable() { prepare(); return reverse_; }   // step table reversed (flow fields)
    uint8_t minCost() { prepare(); return minCost_; }

    // Cheapest step u -> v of the step table (kSphereNavNone: none); *link set when a link is strictly cheaper than
    // the surface step.
    uint32_t stepCost(int u, int v, bool* link = nullptr) {
        prepare();
        uint32_t s = kSphereNavNone, l = kSphereNavNone;
        const uint32_t surfaceEnd = table_.first[size_t(u)] + (surface_.first[size_t(u) + 1] - surface_.first[size_t(u)]);
        for (uint32_t j = table_.first[size_t(u)]; j < table_.first[size_t(u) + 1]; ++j)
            if (int(table_.steps[j][0]) == v) (j < surfaceEnd ? s : l) = std::min(j < surfaceEnd ? s : l, table_.steps[j][1]);
        if (link) *link = l < s;
        return std::min(s, l);
    }

    // ---- heuristic ----
    uint32_t baseHeuristic(int a, int b) { prepare(); return sphereNavChord(centre_[size_t(a)], centre_[size_t(b)]) * minCost_; }
    // h(v) toward goal for every cell (the GPU Table heuristic and the CPU searches use the same values).
    std::vector<uint32_t> heuristicTable(int goal) {
        prepare();
        LinkHeuristic lh;
        auto base = [&](uint32_t a, uint32_t b) { return baseHeuristic(int(a), int(b)); };
        lh.target(&links_, uint32_t(goal), base);
        std::vector<uint32_t> h(static_cast<size_t>(cellCount()));
        for (int v = 0; v < cellCount(); ++v) h[size_t(v)] = lh(uint32_t(v), base);
        return h;
    }

    // ---- A* ----
    SpherePath findPath(int start, int goal, int maxSettled = INT_MAX) {
        prepare();
        SpherePath p;
        if (!open(start) || !open(goal)) { if (open(start)) p.cells.push_back(start); finishPath(p); return p; }
        LinkHeuristic lh;
        auto base = [&](uint32_t a, uint32_t b) { return baseHeuristic(int(a), int(b)); };
        lh.target(&links_, uint32_t(goal), base);
        auto heur = [&](int v) { return lh(uint32_t(v), base); };
        CellAStarQuery q;
        q.begin(scratch_, size_t(cellCount()), start, goal, maxSettled, heur);
        q.step(SIZE_MAX, heur, [&](int u, auto&& relax) { tableSteps(table_, u, relax); });
        p.reached = q.result(p.cells);
        p.settled = q.settled();
        p.cost = scratch_.g[size_t(p.cells.back())];
        finishPath(p);
        return p;
    }
    // Plain Dijkstra distances from one cell (reference and tools).
    std::vector<uint32_t> distancesFrom(int start) {
        prepare();
        std::vector<uint32_t> d(size_t(cellCount()), kSphereNavNone);
        if (!open(start)) return d;
        integerDijkstra<int>(d, {{start, 0u}}, [&](int u, auto&& visit) { tableSteps(table_, u, visit); });
        return d;
    }

    // ---- flow fields ----
    SphereFlowField flowField(const std::vector<int>& goals) {
        prepare();
        SphereFlowField f;
        std::vector<std::pair<int, uint32_t>> seeds;
        for (int g : goals) if (open(g)) { f.goals.push_back(g); seeds.push_back({g, 0u}); }
        f.value.assign(size_t(cellCount()), SphereFlowField::kUnreachable);
        integerDijkstra<int>(f.value, seeds, [&](int u, auto&& visit) { tableSteps(reverse_, u, visit); });
        return f;
    }
    // Index of the descent step in stepTable().steps (kSphereNavNone: none; goals and unreachable cells have none).
    uint32_t flowStep(const SphereFlowField& f, int cell) {
        prepare();
        const uint32_t v = f.value[size_t(cell)];
        uint32_t best = kSphereNavNone;
        uint64_t bestCost = UINT64_MAX;
        for (uint32_t j = table_.first[size_t(cell)]; j < table_.first[size_t(cell) + 1]; ++j) {
            const uint32_t vn = f.value[table_.steps[j][0]];
            if (vn >= v) continue;
            const uint64_t c = uint64_t(vn) + table_.steps[j][1];
            if (c < bestCost) { bestCost = c; best = j; }
        }
        return best;
    }
    int flowNext(const SphereFlowField& f, int cell) {
        const uint32_t j = flowStep(f, cell);
        return j == kSphereNavNone ? -1 : int(table_.steps[j][0]);
    }
    // Descent from a cell until a goal (or a cell without descent); start included.
    std::vector<int> flowFollow(const SphereFlowField& f, int cell, size_t maxSteps = SIZE_MAX) {
        std::vector<int> out{cell};
        for (size_t k = 0; k < maxSteps; ++k) { const int n = flowNext(f, out.back()); if (n < 0) break; out.push_back(n); }
        return out;
    }

    // ---- HPA* ----
    // Clusters: cube-sphere face tiles of side `span` (<= 16), geodesic coarse-grid patches of about span x span
    // cells, other topologies: one cluster per cell id / (span * span) block (prefer buildHpaClusters there).
    void buildHpa(int span = 16) {
        span = std::clamp(span, 2, CellClusterTopo::kC);
        hpa_ = CellClusterTopo{};
        const int n = cellCount();
        if (cube_) {
            const int N = cube_->cubeSphere().faceSize(), tiles = (N + span - 1) / span;
            hpa_.clusterOfCell.assign(size_t(n), -1);
            hpa_.bodyFirst.push_back(0);
            for (int f = 0; f < 6; ++f)
                for (int ty = 0; ty < tiles; ++ty)
                    for (int tx = 0; tx < tiles; ++tx) {
                        CellClusterTopo::Cluster c;
                        c.gx0 = tx * span; c.gy0 = f * N + ty * span;
                        c.cw = std::min(span, N - tx * span); c.ch = std::min(span, N - ty * span);
                        const int id = int(hpa_.clusters.size());
                        for (int y = 0; y < c.ch; ++y)
                            for (int x = 0; x < c.cw; ++x) hpa_.clusterOfCell[size_t((c.gy0 + y) * N + c.gx0 + x)] = id;
                        hpa_.clusters.push_back(c);
                    }
            hpa_.bodyFirst.push_back(int32_t(hpa_.clusters.size()));
            const spatial::CubeSphere& cs = cube_->cubeSphere();
            cellClusterTopoBorders(hpa_, N, [&](int cell, int dir) { return cs.neighbor(cell, kCellDx[dir], kCellDy[dir]); });
            finishHpaTopology();
            return;
        }
        std::vector<int32_t> cl(static_cast<size_t>(n));
        if (geo_) {
            const spatial::GeodesicSphere coarse((geo_->frequency() + span - 1) / span);
            for (int c = 0; c < n; ++c) cl[size_t(c)] = coarse.cellFromDir(cellDir(c));
        } else {
            for (int c = 0; c < n; ++c) cl[size_t(c)] = c / (span * span);
        }
        buildHpaClusters(std::move(cl));
    }
    // Caller clusters: a cluster id >= 0 per cell (connected patches work best; a split cluster stays correct).
    void buildHpaClusters(std::vector<int32_t> clusterOfCell) {
        if (clusterOfCell.size() != size_t(cellCount())) throw std::invalid_argument("NAV: sphere cluster count");
        hpa_ = CellClusterTopo{};
        int32_t nc = 0;
        for (int32_t c : clusterOfCell) { if (c < 0) throw std::invalid_argument("NAV: sphere cluster id"); nc = std::max(nc, c + 1); }
        hpa_.clusterOfCell = std::move(clusterOfCell);
        hpa_.clusters.assign(size_t(nc), {});
        hpa_.bodyFirst = {0, nc};
        // borders: every topology step between two clusters, from the lower cluster; per border its a-side cells in
        // chain order (consecutive cells adjacent, else a new run), one pair per (a cell, b neighbour)
        std::vector<std::pair<std::pair<int32_t, int32_t>, std::pair<int32_t, int32_t>>> raw;   // ((a, b), (ca, cb))
        for (int u = 0; u < cellCount(); ++u)
            for (uint32_t j = steps_.first[size_t(u)]; j < steps_.first[size_t(u) + 1]; ++j) {
                const int v = int(steps_.to[j]);
                const int32_t a = hpa_.clusterOfCell[size_t(u)], b = hpa_.clusterOfCell[size_t(v)];
                if (a < b) raw.push_back({{a, b}, {u, v}});
            }
        std::sort(raw.begin(), raw.end());
        for (size_t i = 0; i < raw.size();) {
            size_t e = i;
            while (e < raw.size() && raw[e].first == raw[i].first) ++e;
            CellClusterTopo::Border bd; bd.a = raw[i].first.first; bd.b = raw[i].first.second;
            std::vector<int32_t> side;
            for (size_t k = i; k < e; ++k) if (side.empty() || side.back() != raw[k].second.first) side.push_back(raw[k].second.first);
            std::vector<uint8_t> used(side.size(), 0);
            auto adjacent = [&](int32_t x, int32_t y) {
                for (uint32_t j = steps_.first[size_t(x)]; j < steps_.first[size_t(x) + 1]; ++j) if (int32_t(steps_.to[j]) == y) return true;
                return false;
            };
            auto degree = [&](size_t s) { int d = 0; for (size_t t = 0; t < side.size(); ++t) d += t != s && adjacent(side[s], side[t]); return d; };
            int32_t block = 0, pos = 0;
            int32_t prev = -1;
            for (size_t done = 0; done < side.size(); ++done) {
                size_t pick = SIZE_MAX;   // next: lowest unused neighbour of prev, else the lowest unused chain end
                if (prev >= 0) for (size_t t = 0; t < side.size() && pick == SIZE_MAX; ++t) if (!used[t] && adjacent(prev, side[t])) pick = t;
                if (pick == SIZE_MAX) {
                    int bestDeg = INT_MAX;
                    for (size_t t = 0; t < side.size(); ++t) if (!used[t]) { const int dg = degree(t); if (dg < bestDeg) { bestDeg = dg; pick = t; } }
                    if (prev >= 0) { ++block; pos = 0; }
                }
                used[pick] = 1; prev = side[pick];
                for (size_t k = i; k < e; ++k) {
                    if (raw[k].second.first != prev) continue;
                    if (pos == CellClusterTopo::kC) { ++block; pos = 0; }
                    bd.pairs.push_back(raw[k].second);
                    bd.keys.push_back(block * CellClusterTopo::kC + pos++);
                }
            }
            hpa_.borders.push_back(std::move(bd));
            hpa_.clusters[size_t(raw[i].first.first)].borders.push_back(int32_t(hpa_.borders.size() - 1));
            hpa_.clusters[size_t(raw[i].first.second)].borders.push_back(int32_t(hpa_.borders.size() - 1));
            i = e;
        }
        finishHpaTopology();
    }
    const CellClusterTopo& hpaTopology() const { return hpa_; }
    const CellClusterHpaGraph& hpaGraph() { refreshHpa(); return graph_; }
    // The next refresh rebuilds the whole graph (reference for the incremental refresh).
    void invalidateHpa() { hpaFull_ = true; hpaDirty_ = true; }
    const SphereHpaRefresh& lastHpaRefresh() const { return hpaRefresh_; }
    int clusterOf(int cell) const { return hpa_.clusterOfCell.empty() ? -1 : hpa_.clusterOfCell[size_t(cell)]; }
    // Steps of the step table inside cluster c (global ids; reverse: the reversed table), for the GPU twins of the
    // intra-cluster costs.
    CellStepTable clusterTable(int c, bool reverse) {
        prepare();
        const CellStepTable& t = reverse ? reverse_ : table_;
        return bakeCellSteps(size_t(cellCount()), [&](int u, auto&& relax) {
            if (clusterOf(u) != c) return;
            for (uint32_t j = t.first[size_t(u)]; j < t.first[size_t(u) + 1]; ++j)
                if (clusterOf(int(t.steps[j][0])) == c) relax(int(t.steps[j][0]), t.steps[j][1]);
        });
    }
    // Abstract part of an HPA* query (no refinement). found = false when start and goal share a cluster or the
    // route graph has no route.
    SphereHpaPlan planHpa(int start, int goal) {
        refreshHpa();
        SphereHpaPlan pl;
        if (!open(start) || !open(goal) || hpa_.clusters.empty()) return pl;
        pl.startCluster = clusterOf(start); pl.goalCluster = clusterOf(goal);
        if (pl.startCluster == pl.goalCluster) return pl;
        const auto& ns = graph_.nodes[size_t(pl.startCluster)], &ng = graph_.nodes[size_t(pl.goalCluster)];
        std::vector<uint32_t> d;
        clusterDijkstra(pl.startCluster, start, false, d);
        for (int32_t c : ns) pl.fromS.push_back(d[size_t(local_[size_t(c)])]);
        clusterDijkstra(pl.goalCluster, goal, true, d);
        for (int32_t c : ng) pl.toT.push_back(d[size_t(local_[size_t(c)])]);
        LinkHeuristic lh;
        auto base = [&](uint32_t a, uint32_t b) { return baseHeuristic(int(a), int(b)); };
        lh.target(&links_, uint32_t(goal), base);
        pl.route = bakeClusterHpaRoute(graph_, hpa_, start, goal, [&](int cell) { return lh(uint32_t(cell), base); }, pl.fromS, pl.toT,
                                       [&](int cell, int across) { return stepCost(cell, across); });
        std::vector<int> ids;
        CellAStarQuery q;
        const CellRouteGraph& r = pl.route;
        auto heur = [&](int v) { return r.heur[size_t(v)]; };
        q.begin(hpaScratch_, r.table.nodes(), int(r.start), int(r.goal), INT_MAX, heur);
        q.step(SIZE_MAX, heur, [&](int u, auto&& relax) { tableSteps(r.table, u, relax); });
        pl.found = q.result(ids);
        pl.settled = q.settled();
        if (pl.found) for (int id : ids) pl.way.push_back(r.cellOf[size_t(id)]);
        return pl;
    }
    // HPA* path: abstract route refined with A* per intra-cluster stretch. Start and goal in one cluster: plain A*.
    SpherePath findPathHpa(int start, int goal, SphereHpaStats* stats = nullptr) {
        refreshHpa();
        if (stats) { *stats = {}; stats->clusters = hpa_.clusters.size(); for (const auto& nd : graph_.nodes) stats->entrances += nd.size(); }
        SpherePath p;
        if (!open(start) || !open(goal)) { if (open(start)) p.cells.push_back(start); finishPath(p); return p; }
        if (hpa_.clusters.empty() || clusterOf(start) == clusterOf(goal)) {
            p = findPath(start, goal);
            if (stats) stats->refineSettled = p.settled;
            return p;
        }
        const SphereHpaPlan pl = planHpa(start, goal);
        if (stats) { stats->abstractSettled = pl.settled; stats->usedHierarchy = true; }
        if (!pl.found) { p.cells.push_back(start); finishPath(p); return p; }
        p.cells.push_back(start);
        for (size_t i = 0; i + 1 < pl.way.size(); ++i) {
            const int a = pl.way[i], b = pl.way[i + 1];
            if (a == b) continue;
            if (clusterOf(a) != clusterOf(b)) { p.cells.push_back(b); p.cost += stepCost(a, b); continue; }
            const SpherePath seg = findPath(a, b);
            if (stats) stats->refineSettled += seg.settled;
            if (!seg.reached) { p.cells.clear(); p.cells.push_back(start); p.cost = 0; finishPath(p); return p; }
            p.cells.insert(p.cells.end(), seg.cells.begin() + 1, seg.cells.end());
            p.cost += seg.cost;
        }
        p.reached = true;
        finishPath(p);
        return p;
    }

    // ---- great-circle line of sight and smoothing ----
    // Samples of the walk a -> b (0: longer than kSphereLineMaxSamples allows).
    uint32_t lineSamples(int a, int b) const {
        const uint64_t n = uint64_t(sphereNavChord(centre_[size_t(a)], centre_[size_t(b)])) * kSphereLineSamplesPerStep / minStepChord_ + 1;
        return n > kSphereLineMaxSamples ? 0u : uint32_t(n);
    }
    // Sample i (1..n) of the walk: A (n - i) + B i as a Fixed-raw vector (any non-zero vector works for cellFromDir).
    Vec3 lineSample(int a, int b, uint32_t n, uint32_t i) const {
        const auto& A = centre_[size_t(a)], &B = centre_[size_t(b)];
        auto c = [&](int k) { return sphereQ16(int64_t(A[size_t(k)]) * (n - i) + int64_t(B[size_t(k)]) * i); };
        return {c(0), c(1), c(2)};
    }
    // Cost of the legal surface step u -> v, first in step order (kSphereNavNone: none): the walks' step rule
    // (lineWalk here, the smooth-route walks of SphereRoute.h).
    uint32_t surfaceStep(int u, int v) {
        prepare();
        for (uint32_t j = surface_.first[size_t(u)]; j < surface_.first[size_t(u) + 1]; ++j)
            if (int(surface_.steps[j][0]) == v) return surface_.steps[j][1];
        return kSphereNavNone;
    }
    SphereLine lineWalk(int a, int b, std::vector<int>* cells = nullptr) {
        prepare();
        SphereLine r;
        r.stop = a;
        if (cells) cells->push_back(a);
        const uint32_t n = lineSamples(a, b);
        r.samples = n;
        if (!n) return r;
        int cur = a;
        for (uint32_t i = 1; i <= n; ++i) {
            const int c = topo_.cellFromDir(lineSample(a, b, n, i));
            if (c == cur) continue;
            const uint32_t step = surfaceStep(cur, c);
            if (step == kSphereNavNone) { r.stop = cur; return r; }
            r.cost += step; ++r.entered; cur = c;
            if (cells) cells->push_back(c);
        }
        r.stop = cur;
        r.clear = cur == b;
        return r;
    }
    // visible(i, j) of the smoothing rule over a cell path (prefix: cost of cells[0..k]).
    bool shortcutVisible(const SpherePath& p, const std::vector<uint64_t>& prefix, size_t i, size_t j) {
        for (size_t k = i + 1; k <= j; ++k) if (k < p.viaLink.size() && p.viaLink[k]) return false;
        const SphereLine l = lineWalk(p.cells[i], p.cells[j]);
        return l.clear && uint64_t(l.cost) <= prefix[j] - prefix[i];
    }
    std::vector<uint64_t> pathPrefix(const SpherePath& p) {
        std::vector<uint64_t> prefix(p.cells.size(), 0);
        for (size_t k = 1; k < p.cells.size(); ++k) prefix[k] = prefix[k - 1] + stepCost(p.cells[k - 1], p.cells[k]);
        return prefix;
    }
    // Great-circle smoothing of a cell path (window: look-ahead in path cells).
    SphereRoute smoothPath(const SpherePath& p, size_t window = 64) {
        prepare();
        SphereRoute r;
        if (p.cells.empty()) return r;
        const auto prefix = pathPrefix(p);
        const auto kept = stringPullIndices(p.cells.size(), window, [&](size_t i, size_t j) { return shortcutVisible(p, prefix, i, j); });
        return routeFromKept(p, prefix, kept);
    }
    // The route for given kept indices (from a GPU visibility pass, for instance).
    SphereRoute routeFromKept(const SpherePath& p, const std::vector<uint64_t>& prefix, const std::vector<size_t>& kept) {
        SphereRoute r;
        r.vertices.push_back(p.cells[0]); r.viaLink.push_back(0); r.cells.push_back(p.cells[0]);
        size_t i = 0;
        for (size_t j : kept) {
            std::vector<int> walk;
            const SphereLine l = j == i + 1 ? SphereLine{} : lineWalk(p.cells[i], p.cells[j], &walk);
            const bool link = j < p.viaLink.size() && p.viaLink[j];
            if (j > i + 1 && l.clear && uint64_t(l.cost) <= prefix[j] - prefix[i]) {
                r.cells.insert(r.cells.end(), walk.begin() + 1, walk.end());
                r.cost += l.cost;
            } else {   // the original step (j == i + 1)
                r.cells.push_back(p.cells[j]);
                r.cost += uint32_t(prefix[j] - prefix[i]);
            }
            r.vertices.push_back(p.cells[j]); r.viaLink.push_back(link ? 1 : 0);
            i = j;
        }
        return r;
    }
    // Arc length of a route in turns (sum of the great-circle arcs between vertices; link hops count their arc too).
    Fixed routeTurns(const SphereRoute& r) const {
        Fixed t{};
        for (size_t k = 1; k < r.vertices.size(); ++k) t += spatial::sphereArcTurns(cellDir(r.vertices[k - 1]), cellDir(r.vertices[k]));
        return t;
    }
    // Position and heading `turns` along the route (constant angular speed per arc; clamped to the ends). heading:
// the unit tangent of the arc's great circle (normal(a x b) x dir), well defined everywhere on the arc.
    SpherePose sampleRoute(const SphereRoute& r, Fixed turns) const {
        SpherePose pose;
        if (r.vertices.empty()) return pose;
        if (r.vertices.size() == 1) { pose.dir = cellDir(r.vertices[0]); pose.end = true; return pose; }
        Fixed left = turns < Fixed{} ? Fixed{} : turns;
        for (size_t k = 1; k < r.vertices.size(); ++k) {
            const Vec3 a = cellDir(r.vertices[k - 1]), b = cellDir(r.vertices[k]);
            const Fixed arc = spatial::sphereArcTurns(a, b);
            if (left < arc || k + 1 == r.vertices.size()) {
                bool reached = false;
                pose.segment = k - 1;
                pose.dir = spatial::sphereRotateToward(a, b, left, &reached);
                pose.heading = fxNormalize(fxCross(fxNormalize(fxCross(a, b)), pose.dir));   // along the arc's great circle
                pose.end = reached && k + 1 == r.vertices.size();
                return pose;
            }
            left -= arc;
        }
        return pose;
    }

private:
    const spatial::SphereCellTopology& topo_;
    const spatial::CubeSphereTopology* cube_ = nullptr;
    const spatial::GeodesicSphere* geo_ = nullptr;
    spatial::SphereSteps steps_;
    std::vector<std::array<int32_t, 3>> centre_;
    std::vector<std::array<int32_t, 2>> side_;
    std::vector<uint8_t> cost_;
    GridLinks links_;
    uint32_t minStepChord_ = 1;
    uint8_t minCost_ = 1;
    bool dirty_ = true, hpaDirty_ = true, hpaFull_ = true;
    std::vector<int32_t> hpaCells_;                  // cells whose cost changed since the last HPA* refresh
    std::vector<uint32_t> hpaLinks_;                 // links toggled since the last HPA* refresh
    std::vector<uint32_t> inflFirst_, infl_;         // per cell x: cells whose outgoing surface steps depend on x
    std::vector<std::vector<uint32_t>> clusterLinks_;   // per cluster: link edges with an end in it (ends in two clusters)
    SphereHpaRefresh hpaRefresh_;
    CellStepTable surface_, table_, reverse_;
    CellSearchScratch scratch_, hpaScratch_;
    CellClusterTopo hpa_;
    CellClusterHpaGraph graph_;
    std::vector<int32_t> local_;                     // per cell: index inside its cluster
    std::vector<std::vector<int32_t>> members_;      // per cluster: cells ascending

    template <class Relax> void surfaceSteps(int u, Relax&& relax) const {
        if (!open(u)) return;
        for (uint32_t j = steps_.first[size_t(u)]; j < steps_.first[size_t(u) + 1]; ++j) {
            const int v = int(steps_.to[j]);
            if (!open(v)) continue;
            const auto& s = side_[j];
            if (s[0] != -1 && (!open(s[0]) || !open(s[1]))) continue;
            relax(v, (steps_.cost[j] + 1u) * cost_[size_t(v)]);
        }
    }
    template <class Relax> static void tableSteps(const CellStepTable& t, int u, Relax&& relax) {
        for (uint32_t j = t.first[size_t(u)]; j < t.first[size_t(u) + 1]; ++j) relax(int(t.steps[j][0]), t.steps[j][1]);
    }
    void finishPath(SpherePath& p) {
        p.viaLink.assign(p.cells.size(), 0);
        for (size_t k = 1; k < p.cells.size(); ++k) { bool l = false; stepCost(p.cells[k - 1], p.cells[k], &l); p.viaLink[k] = l; }
    }
    void finishHpaTopology() {
        const size_t nc = hpa_.clusters.size();
        members_.assign(nc, {});
        local_.assign(size_t(cellCount()), -1);
        for (int c = 0; c < cellCount(); ++c) {
            const int32_t k = hpa_.clusterOfCell[size_t(c)];
            local_[size_t(c)] = int32_t(members_[size_t(k)].size());
            members_[size_t(k)].push_back(c);
        }
        hpaDirty_ = true; hpaFull_ = true;
    }
    // Dijkstra inside cluster c from `src` (reverse: costs to src), local indices.
    void clusterDijkstra(int c, int src, bool reverse, std::vector<uint32_t>& d) {
        const CellStepTable& t = reverse ? reverse_ : table_;
        const auto& mem = members_[size_t(c)];
        d.assign(mem.size(), kSphereNavNone);
        integerDijkstra<int32_t>(d, {{local_[size_t(src)], 0u}}, [&](int32_t lu, auto&& visit) {
            const int u = mem[size_t(lu)];
            for (uint32_t j = t.first[size_t(u)]; j < t.first[size_t(u) + 1]; ++j) {
                const int v = int(t.steps[j][0]);
                if (hpa_.clusterOfCell[size_t(v)] == c) visit(local_[size_t(v)], t.steps[j][1]);
            }
        });
    }
    // Entrance pairs (own cell, cell across or -1) of cluster c: its borders' entrances and the open enabled links
    // between c and another cluster (edges: candidate link edges; all edges when null).
    void clusterPairs(size_t c, const std::vector<uint32_t>* edges, std::vector<std::pair<int32_t, int32_t>>& pr) const {
        pr.clear();
        for (int32_t bi : hpa_.clusters[c].borders) {
            const auto& B = hpa_.borders[size_t(bi)];
            for (const auto& t : graph_.trans[size_t(bi)]) pr.push_back(size_t(B.a) == c ? t : std::pair<int32_t, int32_t>{t.second, t.first});
        }
        auto edge = [&](uint32_t e) {
            const auto& x = links_.edge(e);
            if (!links_.enabled(e) || !open(int(x.from)) || !open(int(x.to))) return;
            const int32_t a = hpa_.clusterOfCell[x.from], b = hpa_.clusterOfCell[x.to];
            if (a == b) return;
            if (size_t(a) == c) pr.push_back({int32_t(x.from), int32_t(x.to)});
            if (size_t(b) == c) pr.push_back({int32_t(x.to), -1});
        };
        if (edges) for (uint32_t e : *edges) edge(e);
        else for (uint32_t e = 0; e < links_.edgeCount(); ++e) edge(e);
        std::sort(pr.begin(), pr.end());
        pr.erase(std::unique(pr.begin(), pr.end()), pr.end());
    }
    // Node list, partners and (when costs) intra-cluster costs of cluster c from its pairs.
    void clusterNodes(size_t c, const std::vector<std::pair<int32_t, int32_t>>& pr, bool costs) {
        auto& nodes = graph_.nodes[c];
        auto& part = graph_.partners[c];
        nodes.clear(); part.clear();
        for (const auto& [a, b] : pr) {
            if (nodes.empty() || nodes.back() != a) { nodes.push_back(a); part.push_back({}); }
            if (b >= 0) part.back().push_back(b);
        }
        graph_.dirty[c] = 0;
        if (!costs) return;
        const size_t k = nodes.size();
        auto& dist = graph_.dist[c];
        dist.assign(k * k, kSphereNavNone);
        std::vector<uint32_t> d;
        for (size_t i = 0; i < k; ++i) {
            clusterDijkstra(int(c), nodes[i], false, d);
            for (size_t j = 0; j < k; ++j) dist[i * k + j] = d[size_t(local_[size_t(nodes[j])])];
        }
    }
    void refreshHpa() {
        prepare();
        if (!hpaDirty_ || hpa_.clusters.empty()) { if (hpa_.clusters.empty()) { hpaCells_.clear(); hpaLinks_.clear(); } return; }
        hpaDirty_ = false;
        const size_t nc = hpa_.clusters.size();
        auto cross = [&](int a, int b) { return stepCost(a, b) != kSphereNavNone && stepCost(b, a) != kSphereNavNone && !linkOnly(a, b) && !linkOnly(b, a); };
        std::vector<std::pair<int32_t, int32_t>> pr;
        hpaRefresh_ = {};
        if (hpaFull_ || graph_.nodes.size() != nc) {
            hpaFull_ = false; hpaCells_.clear(); hpaLinks_.clear();
            hpaRefresh_.full = true; hpaRefresh_.dirtyClusters = nc; hpaRefresh_.borders = hpa_.borders.size(); hpaRefresh_.costClusters = nc;
            graph_.init(hpa_, 0);
            for (size_t bi = 0; bi < hpa_.borders.size(); ++bi) cellClusterHpaBorder(graph_, hpa_, int(bi), cross);
            clusterLinks_.assign(nc, {});
            for (uint32_t e = 0; e < links_.edgeCount(); ++e) {
                const int32_t a = hpa_.clusterOfCell[links_.edge(e).from], b = hpa_.clusterOfCell[links_.edge(e).to];
                if (a != b) { clusterLinks_[size_t(a)].push_back(e); clusterLinks_[size_t(b)].push_back(e); }
            }
            for (size_t c = 0; c < nc; ++c) { clusterPairs(c, &clusterLinks_[c], pr); clusterNodes(c, pr, true); }
            graph_.anyDirty = false;
            return;
        }
        // incremental: clusters whose steps (or link ends) depend on an edited cell / link
        if (inflFirst_.empty()) buildInfluence();
        std::vector<uint8_t> dirtyC(nc, 0), touched(nc, 0);
        auto markLinksOf = [&](uint32_t cell) {
            auto mark = [&](uint32_t e) { dirtyC[size_t(hpa_.clusterOfCell[links_.edge(e).from])] = 1; dirtyC[size_t(hpa_.clusterOfCell[links_.edge(e).to])] = 1; };
            links_.forOut(cell, mark); links_.forIn(cell, mark);
        };
        for (int32_t x : hpaCells_) {
            for (uint32_t k = inflFirst_[size_t(x)]; k < inflFirst_[size_t(x) + 1]; ++k) dirtyC[size_t(hpa_.clusterOfCell[infl_[k]])] = 1;
            markLinksOf(uint32_t(x));
        }
        for (uint32_t l : hpaLinks_) {
            dirtyC[size_t(hpa_.clusterOfCell[links_.link(l).from])] = 1;
            dirtyC[size_t(hpa_.clusterOfCell[links_.link(l).to])] = 1;
        }
        hpaCells_.clear(); hpaLinks_.clear();
        for (size_t bi = 0; bi < hpa_.borders.size(); ++bi) {
            const auto& B = hpa_.borders[bi];
            if (!dirtyC[size_t(B.a)] && !dirtyC[size_t(B.b)]) continue;
            cellClusterHpaBorder(graph_, hpa_, int(bi), cross);
            touched[size_t(B.a)] = touched[size_t(B.b)] = 1;
            ++hpaRefresh_.borders;
        }
        for (size_t c = 0; c < nc; ++c) {
            hpaRefresh_.dirtyClusters += dirtyC[c];
            if (!dirtyC[c] && !touched[c]) continue;
            clusterPairs(c, &clusterLinks_[c], pr);
            // a clean cluster keeps its costs when its node list is unchanged (its inner steps did not change)
            bool same = !dirtyC[c] && pr.size() >= graph_.nodes[c].size();
            if (same) {
                size_t k = 0;
                for (size_t i = 0; i < pr.size() && same; ++i)
                    if (i == 0 || pr[i].first != pr[i - 1].first) same = k < graph_.nodes[c].size() && graph_.nodes[c][k++] == pr[i].first;
                same = same && k == graph_.nodes[c].size();
            }
            clusterNodes(c, pr, !same);
            hpaRefresh_.costClusters += !same;
        }
        graph_.anyDirty = false;
    }
    void buildInfluence() {
        const int n = cellCount();
        std::vector<std::pair<uint32_t, uint32_t>> e;   // (x, u): u's outgoing steps depend on x
        for (int u = 0; u < n; ++u) {
            e.push_back({uint32_t(u), uint32_t(u)});
            for (uint32_t j = steps_.first[size_t(u)]; j < steps_.first[size_t(u) + 1]; ++j) {
                e.push_back({steps_.to[j], uint32_t(u)});
                for (int32_t s : side_[j]) if (s >= 0) e.push_back({uint32_t(s), uint32_t(u)});
            }
        }
        std::sort(e.begin(), e.end());
        e.erase(std::unique(e.begin(), e.end()), e.end());
        inflFirst_.assign(size_t(n) + 1, 0);
        infl_.clear();
        for (const auto& [x, u] : e) { ++inflFirst_[size_t(x) + 1]; infl_.push_back(u); }
        for (int c = 0; c < n; ++c) inflFirst_[size_t(c) + 1] += inflFirst_[size_t(c)];
    }
    // u -> v exists only as a link (no legal surface step).
    bool linkOnly(int u, int v) {
        for (uint32_t j = surface_.first[size_t(u)]; j < surface_.first[size_t(u) + 1]; ++j) if (int(surface_.steps[j][0]) == v) return false;
        return true;
    }
};

} // namespace aiverse::nav
