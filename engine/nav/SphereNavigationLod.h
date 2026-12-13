// Multi-resolution (level-of-detail) planet search over SphereNavigation (NAV, planet polish 4.1.0).
//
// Levels
//  - Level 0 is the caller's SphereNavigation (the fine planet). Level l >= 1 is a coarser topology of the same kind:
//    cube-sphere face size N >> l, geodesic frequency n >> l, while that stays >= 2 (at most maxLevels coarse levels;
//    other topologies have no coarse level). Every level is its own SphereNavigation, so every coarse search, table
//    and GPU twin is the planet's own (A*, HPA*, flow fields, GpuCellSearch kernels).
//  - Parent map (deterministic, nested): parent_l(c) = level(l + 1).topology().cellFromDir(centre of level-l cell c),
//    SPATIUM's exact cellFromDir (GPU twins GpuCubeSphere / GpuGeodesicSphere). fineToLevel(l) composes the parent
//    maps from level 0, so each level-l cell owns exactly the fine cells of its children (nesting holds by
//    construction, not by geometry). A coarse cell may own no fine cell; it is then blocked.
//  - Coarse cost class of a level-l cell with M fine members, O of them open, S = sum of the open members' classes:
//      O == 0: 0 (blocked);  else min(255, ceil(ceil(S / O) * M / O))
//    i.e. the mean open class, scaled up by the inverse open fraction. Guaranteed: a coarse cell is open iff at least
//    one of its fine cells is open ("passable if any"); a coarse step costs the coarse chord times that class. Coarse
//    connectivity does NOT imply fine connectivity (nor the converse: corner rules, Voronoi-shaped parents), which is
//    why every corridor search falls back to the full fine search.
//  - Links: fine link i maps to a coarse link (parent of from, parent of to, same cost / direction / enabled flag) on
//    every level where its two ends fall in different cells; links whose ends share a coarse cell are dropped there.
//  - Edits: setCellCost / setLinkEnabled here update the fine navigation and every level incrementally (O(levels));
//    after editing the fine navigation directly call sync() (O(fine cells)).
//
// Corridor search (findPathLod)
//  1. level = pickLevel(start, goal) unless given: d = floor(chord) / fine minStepChord (in fine steps); level 0
//     when d < nearSteps, else the largest l < levelCount() with d >= nearSteps * 2^(l-1) (far = coarse).
//  2. Coarse route: A* on level l between the parents of start and goal (findPath of that level, with its links).
//  3. Corridor: the coarse route's cells dilated by `margin` rings of the level's topology neighbours (blocked cells
//     included); a fine cell is inside when its level-l ancestor is.
//  4. Fine A* restricted to the corridor: the fine step table, where a step counts only when both its cells are
//     inside (links included). Same keys, heuristic (fine heuristicTable(goal)) and fallback as findPath.
//  5. Fallback: when the coarse route or the corridor search does not reach the goal, the full fine findPath.
//  Guarantees: the result is a legal fine path; reached == findPath(start, goal).reached (reachability is never
//  lost); cost >= optimal, and when the corridor search succeeds cost is the optimum inside the corridor (equal to
//  findPath when the optimal path lies inside it). maxSettled bounds each fine search separately.
//  GPU (GpuSphereNavigationLod.h): the masked step table (maskedTable: same CSR layout as the fine table, a step
//  with an end outside the corridor becomes the self step u -> u, which never improves g, so the CPU's "skip" and
//  the GPU Search kernel agree) is built by the Mask kernel; searches are GpuCellSearch Search queries.
//
// Corridor flow fields: flowFieldInCorridor = multi-goal reverse Dijkstra over the masked reverse table (values
// outside the corridor stay unreachable, except goals), flowStepInCorridor = descent over the masked step table
// (step index into the fine stepTable(), the GPU Descent kernel over maskedTable(stepTable())).
// All values are integers with fixed orders, so results are identical on every platform.
#pragma once
#include <memory>
#include "engine/nav/SphereNavigation.h"

namespace aiverse::nav {

struct SphereCorridor {
    int level = 0;                  // LOD level of the mask (0: no corridor, full search)
    bool valid = false;             // the coarse route reached the goal's parent
    std::vector<int> route;         // coarse route cells (level `level`)
    std::vector<uint8_t> coarse;    // per level cell: inside (route + margin rings)
    size_t coarseSettled = 0, coarseCells = 0;
};
struct SphereLodQuery {
    int level = -1;                 // -1: pickLevel
    int margin = 1;                 // corridor rings around the coarse route
    uint32_t nearSteps = 32;        // pickLevel distance scale (fine steps)
    int maxSettled = INT_MAX;       // per fine search
};
struct SphereLodStats {
    int level = 0;
    size_t coarseSettled = 0, corridorSettled = 0, fallbackSettled = 0, corridorCoarseCells = 0;
    bool coarseReached = false, corridorReached = false, fallback = false;
    size_t settled() const { return coarseSettled + corridorSettled + fallbackSettled; }
};

class SphereNavigationLod {
public:
    // fine must outlive this object. maxLevels: coarse levels to build (cube face size / geodesic frequency halves
    // per level while >= 2).
    explicit SphereNavigationLod(SphereNavigation& fine, int maxLevels = 3) : fine_(fine) {
        const auto& t = fine.topology();
        const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&t);
        const auto* geo = dynamic_cast<const spatial::GeodesicSphere*>(&t);
        for (int l = 1; l <= maxLevels; ++l) {
            std::unique_ptr<spatial::SphereCellTopology> ct;
            if (cube && (cube->cubeSphere().faceSize() >> l) >= 2) ct = std::make_unique<spatial::CubeSphereTopology>(cube->cubeSphere().faceSize() >> l);
            else if (geo && (geo->frequency() >> l) >= 2) ct = std::make_unique<spatial::GeodesicSphere>(geo->frequency() >> l);
            if (!ct) break;
            topos_.push_back(std::move(ct));
            navs_.push_back(std::make_unique<SphereNavigation>(*topos_.back()));
        }
        const int nf = fine.cellCount();
        fineTo_.assign(navs_.size() + 1, {});
        parent_.assign(navs_.size(), {});
        for (size_t l = 0; l < navs_.size(); ++l) {
            const SphereNavigation& lower = level(int(l));
            auto& par = parent_[l];
            par.resize(size_t(lower.cellCount()));
            for (int c = 0; c < lower.cellCount(); ++c) par[size_t(c)] = topos_[l]->cellFromDir(lower.cellDir(c));
            auto& ft = fineTo_[l + 1];
            ft.resize(size_t(nf));
            for (int c = 0; c < nf; ++c) ft[size_t(c)] = par[size_t(l == 0 ? c : fineTo_[l][size_t(c)])];
        }
        members_.assign(navs_.size() + 1, {});
        open_.assign(navs_.size() + 1, {});
        sum_.assign(navs_.size() + 1, {});
        for (size_t l = 1; l <= navs_.size(); ++l) {
            members_[l].assign(size_t(navs_[l - 1]->cellCount()), 0);
            for (int c = 0; c < nf; ++c) ++members_[l][size_t(fineTo_[l][size_t(c)])];
        }
        sync();
    }

    int levelCount() const { return int(navs_.size()) + 1; }
    SphereNavigation& level(int l) { return l == 0 ? fine_ : *navs_[size_t(l - 1)]; }
    const SphereNavigation& level(int l) const { return l == 0 ? fine_ : *navs_[size_t(l - 1)]; }
    SphereNavigation& fine() { return fine_; }
    // Level-l cell -> level-(l + 1) cell (l < levelCount() - 1).
    const std::vector<int32_t>& parentMap(int l) const { return parent_[size_t(l)]; }
    // Fine cell -> its level-l ancestor (l >= 1).
    const std::vector<int32_t>& fineToLevel(int l) const { return fineTo_[size_t(l)]; }
    int ancestor(int fineCell, int l) const { return l == 0 ? fineCell : fineTo_[size_t(l)][size_t(fineCell)]; }
    // Fine cells of every level-l cell, CSR (first: level cells + 1, cells ascending per level cell).
    void members(int l, std::vector<uint32_t>& first, std::vector<uint32_t>& cells) const {
        const size_t n = size_t(level(l).cellCount());
        first.assign(n + 1, 0);
        for (int32_t a : fineTo_[size_t(l)]) ++first[size_t(a) + 1];
        for (size_t c = 0; c < n; ++c) first[c + 1] += first[c];
        cells.assign(fineTo_[size_t(l)].size(), 0);
        std::vector<uint32_t> fill(first.begin(), first.end() - 1);
        for (size_t f = 0; f < fineTo_[size_t(l)].size(); ++f) cells[fill[size_t(fineTo_[size_t(l)][f])]++] = uint32_t(f);
    }
    static uint8_t aggregateClass(uint32_t members, uint32_t open, uint32_t sum) {
        if (!open) return 0;
        const uint32_t mean = (sum + open - 1) / open;
        return uint8_t(std::min<uint32_t>(255u, (mean * members + open - 1) / open));
    }

    // ---- edits ----
    void setCellCost(int cell, uint8_t cost) {
        if (cell < 0 || cell >= fine_.cellCount()) return;
        const uint8_t old = fine_.cellCost(cell);
        if (old == cost) return;
        fine_.setCellCost(cell, cost);
        for (size_t l = 1; l < size_t(levelCount()); ++l) {
            const size_t a = size_t(fineTo_[l][size_t(cell)]);
            open_[l][a] = open_[l][a] + (cost != 0) - (old != 0);
            sum_[l][a] = sum_[l][a] + cost - old;
            navs_[l - 1]->setCellCost(int(a), aggregateClass(members_[l][a], open_[l][a], sum_[l][a]));
        }
    }
    void setLinkEnabled(uint32_t link, bool on) {
        fine_.setLinkEnabled(link, on);
        for (size_t l = 1; l < size_t(levelCount()); ++l)
            if (link < linkMap_[l].size() && linkMap_[l][link] >= 0) navs_[l - 1]->setLinkEnabled(uint32_t(linkMap_[l][link]), on);
    }
    // Re-derives every level from the fine navigation (after editing it directly). Unchanged coarse cells and links
    // are left alone, so coarse HPA* graphs refresh incrementally.
    void sync() {
        const int nf = fine_.cellCount();
        for (size_t l = 1; l < size_t(levelCount()); ++l) {
            const size_t n = members_[l].size();
            open_[l].assign(n, 0); sum_[l].assign(n, 0);
            for (int c = 0; c < nf; ++c) {
                const uint8_t k = fine_.cellCost(c);
                const size_t a = size_t(fineTo_[l][size_t(c)]);
                open_[l][a] += k != 0; sum_[l][a] += k;
            }
            for (size_t a = 0; a < n; ++a) navs_[l - 1]->setCellCost(int(a), aggregateClass(members_[l][a], open_[l][a], sum_[l][a]));
        }
        const auto& fl = fine_.links().links();
        bool same = fl.size() == linkSnap_.size();
        for (size_t i = 0; same && i < fl.size(); ++i)
            same = fl[i].from == linkSnap_[i].from && fl[i].to == linkSnap_[i].to && fl[i].cost == linkSnap_[i].cost &&
                   fl[i].bidirectional == linkSnap_[i].bidirectional && fl[i].ticks == linkSnap_[i].ticks;
        if (!same || linkMap_.empty()) {
            linkMap_.assign(size_t(levelCount()), {});
            for (size_t l = 1; l < size_t(levelCount()); ++l) {
                std::vector<GridLink> cl;
                linkMap_[l].assign(fl.size(), -1);
                for (size_t i = 0; i < fl.size(); ++i) {
                    GridLink x = fl[i];
                    x.from = uint32_t(fineTo_[l][x.from]); x.to = uint32_t(fineTo_[l][x.to]);
                    if (x.from == x.to) continue;
                    linkMap_[l][i] = int32_t(cl.size());
                    cl.push_back(x);
                }
                navs_[l - 1]->setLinks(GridLinks(uint32_t(navs_[l - 1]->cellCount()), std::move(cl)));
            }
        } else {
            for (size_t l = 1; l < size_t(levelCount()); ++l)
                for (size_t i = 0; i < fl.size(); ++i)
                    if (linkMap_[l][i] >= 0) navs_[l - 1]->setLinkEnabled(uint32_t(linkMap_[l][i]), fl[i].enabled);
        }
        linkSnap_ = fl;
    }

    // ---- level of detail ----
    int pickLevel(int start, int goal, uint32_t nearSteps = 32) const {
        const uint64_t d = uint64_t(sphereNavChord(fine_.centre(start), fine_.centre(goal))) / std::max(fine_.minStepChord(), 1u);
        int l = 0;
        while (l + 1 < levelCount() && d >= (uint64_t(std::max(nearSteps, 1u)) << l)) ++l;
        return l;
    }
    // Coarse route on level l and its dilated mask.
    SphereCorridor corridor(int l, int start, int goal, int margin = 1) {
        SphereCorridor c;
        c.level = l;
        if (l <= 0 || l >= levelCount()) return c;
        SphereNavigation& nav = level(l);
        const SpherePath p = nav.findPath(ancestor(start, l), ancestor(goal, l));
        c.coarseSettled = p.settled;
        c.valid = p.reached;
        c.route = p.cells;
        c.coarse = dilate(l, p.cells, margin);
        for (uint8_t m : c.coarse) c.coarseCells += m;
        return c;
    }
    // Route cells of level l dilated by `margin` rings of topology neighbours (the GPU Dilate kernel, ring by ring).
    std::vector<uint8_t> dilate(int l, const std::vector<int>& cells, int margin) const {
        const SphereNavigation& nav = level(l);
        const spatial::SphereSteps& st = nav.sphereSteps();
        std::vector<uint8_t> m(size_t(nav.cellCount()), 0);
        std::vector<int> ring;
        for (int c : cells) if (!m[size_t(c)]) { m[size_t(c)] = 1; ring.push_back(c); }
        for (int r = 0; r < margin; ++r) {
            std::vector<int> next;
            for (int u : ring)
                for (uint32_t j = st.first[size_t(u)]; j < st.first[size_t(u) + 1]; ++j) {
                    const int v = int(st.to[j]);
                    if (!m[size_t(v)]) { m[size_t(v)] = 1; next.push_back(v); }
                }
            ring.swap(next);
        }
        return m;
    }
    bool inside(const SphereCorridor& c, int fineCell) const {
        return c.level <= 0 || c.coarse[size_t(fineTo_[size_t(c.level)][size_t(fineCell)])] != 0;
    }
    // A fine table (stepTable() or reverseTable()) with every step whose ends are not both inside the corridor
    // replaced by a self step (same layout and costs: the GPU Mask kernel's output).
    CellStepTable maskedTable(const SphereCorridor& c, const CellStepTable& t) const {
        CellStepTable m = t;
        for (uint32_t u = 0; u < t.nodes(); ++u) {
            const bool in = inside(c, int(u));
            for (uint32_t j = t.first[u]; j < t.first[u + 1]; ++j)
                if (!in || !inside(c, int(t.steps[j][0]))) m.steps[j][0] = u;
        }
        return m;
    }
    // Fine A* restricted to the corridor (no fallback).
    SpherePath findPathInCorridor(const SphereCorridor& c, int start, int goal, int maxSettled = INT_MAX) {
        SphereNavigation& nav = fine_;
        const CellStepTable& table = nav.stepTable();
        SpherePath p;
        if (!nav.open(start) || !nav.open(goal)) { if (nav.open(start)) p.cells.push_back(start); finish(p); return p; }
        LinkHeuristic lh;
        auto base = [&](uint32_t a, uint32_t b) { return nav.baseHeuristic(int(a), int(b)); };
        lh.target(&nav.links(), uint32_t(goal), base);
        auto heur = [&](int v) { return lh(uint32_t(v), base); };
        CellAStarQuery q;
        q.begin(scratch_, size_t(nav.cellCount()), start, goal, maxSettled, heur);
        q.step(SIZE_MAX, heur, [&](int u, auto&& relax) {
            if (!inside(c, u)) return;
            for (uint32_t j = table.first[size_t(u)]; j < table.first[size_t(u) + 1]; ++j)
                if (inside(c, int(table.steps[j][0]))) relax(int(table.steps[j][0]), table.steps[j][1]);
        });
        p.reached = q.result(p.cells);
        p.settled = q.settled();
        p.cost = scratch_.g[size_t(p.cells.back())];
        finish(p);
        return p;
    }
    // Coarse route -> corridor -> fine corridor A*, falling back to the full fine A*.
    SpherePath findPathLod(int start, int goal, const SphereLodQuery& q = {}, SphereLodStats* stats = nullptr) {
        SphereLodStats st;
        SpherePath p;
        st.level = q.level < 0 ? pickLevel(start, goal, q.nearSteps) : std::clamp(q.level, 0, levelCount() - 1);
        if (!fine_.open(start) || !fine_.open(goal)) st.level = 0;
        if (st.level == 0) {
            p = fine_.findPath(start, goal, q.maxSettled);
            st.fallbackSettled = p.settled;
        } else {
            const SphereCorridor c = corridor(st.level, start, goal, q.margin);
            st.coarseSettled = c.coarseSettled; st.coarseReached = c.valid; st.corridorCoarseCells = c.coarseCells;
            if (c.valid) {
                p = findPathInCorridor(c, start, goal, q.maxSettled);
                st.corridorSettled = p.settled; st.corridorReached = p.reached;
            }
            if (!p.reached) {
                p = fine_.findPath(start, goal, q.maxSettled);
                st.fallback = true; st.fallbackSettled = p.settled;
            }
            p.settled = st.settled();
        }
        if (stats) *stats = st;
        return p;
    }

    // ---- corridor flow fields ----
    SphereFlowField flowFieldInCorridor(const SphereCorridor& c, const std::vector<int>& goals) {
        const CellStepTable& rev = fine_.reverseTable();
        SphereFlowField f;
        std::vector<std::pair<int, uint32_t>> seeds;
        for (int g : goals) if (fine_.open(g)) { f.goals.push_back(g); seeds.push_back({g, 0u}); }
        f.value.assign(size_t(fine_.cellCount()), SphereFlowField::kUnreachable);
        integerDijkstra<int>(f.value, seeds, [&](int u, auto&& visit) {
            if (!inside(c, u)) return;
            for (uint32_t j = rev.first[size_t(u)]; j < rev.first[size_t(u) + 1]; ++j)
                if (inside(c, int(rev.steps[j][0]))) visit(int(rev.steps[j][0]), rev.steps[j][1]);
        });
        return f;
    }
    // Descent step (index into the fine stepTable().steps) inside the corridor, kSphereNavNone when none.
    uint32_t flowStepInCorridor(const SphereCorridor& c, const SphereFlowField& f, int cell) {
        const CellStepTable& t = fine_.stepTable();
        const uint32_t v = f.value[size_t(cell)];
        uint32_t best = kSphereNavNone;
        uint64_t bestCost = UINT64_MAX;
        if (!inside(c, cell)) return best;
        for (uint32_t j = t.first[size_t(cell)]; j < t.first[size_t(cell) + 1]; ++j) {
            const int to = int(t.steps[j][0]);
            if (!inside(c, to)) continue;
            const uint32_t vn = f.value[size_t(to)];
            if (vn >= v) continue;
            const uint64_t k = uint64_t(vn) + t.steps[j][1];
            if (k < bestCost) { bestCost = k; best = j; }
        }
        return best;
    }

private:
    SphereNavigation& fine_;
    std::vector<std::unique_ptr<spatial::SphereCellTopology>> topos_;
    std::vector<std::unique_ptr<SphereNavigation>> navs_;
    std::vector<std::vector<int32_t>> parent_, fineTo_, linkMap_;
    std::vector<std::vector<uint32_t>> members_, open_, sum_;
    std::vector<GridLink> linkSnap_;
    CellSearchScratch scratch_;

    void finish(SpherePath& p) {
        p.viaLink.assign(p.cells.size(), 0);
        for (size_t k = 1; k < p.cells.size(); ++k) { bool l = false; fine_.stepCost(p.cells[k - 1], p.cells[k], &l); p.viaLink[k] = l; }
    }
};

} // namespace aiverse::nav
