// Multi-agent paths on a grid (NAV stage 2d): collision-free paths for several agents at once, on NavGrid
// (GridPathfinding.h) with off-mesh links (GridLinks.h).
//
// Time model: one tick per grid step (straight or diagonal) or wait; a link takes GridLink::ticks ticks, during which
// the agent is in transit (kMapfTransit: it occupies no cell). Costs: a step costs what NavGrid::step says (10 / 14 x
// the entered cell's cost), a wait costs MapfConfig::waitCost, a link its cost. An agent stays on its goal after
// arriving (paths are padded with the goal cell).
// Conflicts: vertex (two agents in one cell at one tick) and swap (two agents exchanging cells between ticks t and
// t + 1 by unit steps). mapfPairConflict gives the first conflict of a pair (vertex at t before swap at t), and
// mapfFirstConflict the earliest over all pairs, ties by (a, b).
//
// Solvers:
//  - cooperativeAStar: prioritized planning in agent order with a reservation table (fast, not complete);
//  - conflictBasedSearch: CBS (Sharon et al. 2015), optimal for the sum of costs within its node budget. High level:
//    best-first over constraint trees ordered by (sum of costs, node id); low level: space-time A* with the agent's
//    constraints and the exact link-aware distance field to its goal as heuristic (gridIntegrationField).
// Everything is integer and ordered, so results are deterministic. GPU twin: GpuNavGroups.h (kernel Conflicts: all
// pair conflicts in parallel, bit-identical to mapfPairConflict); the heuristic fields are GpuGridNavigation's.
#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "BestFirstSearch.h"
#include "GridLinks.h"
#include "GridPathfinding.h"

namespace aiverse::nav {

inline constexpr uint32_t kMapfTransit = 0xfffffffeu;

struct MapfAgent { uint32_t start = 0, goal = 0; };
struct MapfConfig {
    uint32_t waitCost = 10;
    uint32_t maxTime = 0;               // last tick a search may reach; 0: last constraint tick + 2 x cells
    uint32_t maxExpansions = 1u << 20;  // per low-level search
    uint32_t maxNodes = 4096;           // CBS constraint-tree nodes
};
struct MapfPath {
    std::vector<uint32_t> cells;        // cell at tick t (kMapfTransit while on a link); empty: no path
    uint64_t cost = 0;
    uint32_t at(uint32_t t) const { return cells.empty() ? kMapfTransit : t < cells.size() ? cells[t] : cells.back(); }
};
struct MapfResult {
    bool solved = false;
    std::vector<MapfPath> paths;
    uint64_t cost = 0;                  // sum of path costs
    uint32_t nodes = 0, searches = 0;   // CBS nodes expanded, low-level searches run
};
enum MapfConflictKind : uint8_t { kMapfNone = 0, kMapfVertex = 1, kMapfSwap = 2 };
struct MapfConflict {
    uint8_t kind = kMapfNone;
    uint32_t a = 0, b = 0, t = 0;
    uint32_t cell = 0, cell2 = 0;       // vertex: the cell; swap: a moves cell -> cell2 (b moves cell2 -> cell)
};

inline MapfConflict mapfPairConflict(const MapfPath& a, const MapfPath& b) {
    MapfConflict c;
    const uint32_t T = uint32_t(std::max(a.cells.size(), b.cells.size()));
    for (uint32_t t = 0; t < T; ++t) {
        const uint32_t pa = a.at(t), pb = b.at(t);
        if (pa != kMapfTransit && pa == pb) { c.kind = kMapfVertex; c.t = t; c.cell = pa; return c; }
        if (t + 1 < T) {
            const uint32_t qa = a.at(t + 1), qb = b.at(t + 1);
            if (pa != kMapfTransit && qa != kMapfTransit && pb != kMapfTransit && qb != kMapfTransit && pa != qa && pa == qb && pb == qa) {
                c.kind = kMapfSwap; c.t = t; c.cell = pa; c.cell2 = qa; return c;
            }
        }
    }
    return c;
}
inline MapfConflict mapfFirstConflict(const std::vector<MapfPath>& paths) {
    MapfConflict best;
    for (uint32_t i = 0; i < paths.size(); ++i)
        for (uint32_t j = i + 1; j < paths.size(); ++j) {
            MapfConflict c = mapfPairConflict(paths[i], paths[j]);
            if (c.kind == kMapfNone) continue;
            c.a = i; c.b = j;
            if (best.kind == kMapfNone || c.t < best.t) best = c;   // pairs run in (a, b) order: ties keep the first
        }
    return best;
}

// Constraints of one agent for the low-level search.
struct MapfConstraints {
    std::set<std::pair<uint32_t, uint32_t>> vertex;                 // (t, cell) forbidden
    std::set<std::tuple<uint32_t, uint32_t, uint32_t>> swap;        // (t, from, to): step from -> to leaving at t forbidden
    std::map<uint32_t, uint32_t> blockedFrom;                       // cell -> first tick it is blocked for good
    uint32_t lastTick = 0;                                          // latest tick named above
    void addVertex(uint32_t cell, uint32_t t) { vertex.insert({t, cell}); lastTick = std::max(lastTick, t); }
    void addSwap(uint32_t from, uint32_t to, uint32_t t) { swap.insert({t, from, to}); lastTick = std::max(lastTick, t + 1); }
    void addBlockedFrom(uint32_t cell, uint32_t t) {
        auto it = blockedFrom.find(cell);
        if (it == blockedFrom.end() || t < it->second) blockedFrom[cell] = t;
        lastTick = std::max(lastTick, t);
    }
    bool cellFree(uint32_t cell, uint32_t t) const {
        if (vertex.count({t, cell})) return false;
        auto it = blockedFrom.find(cell);
        return it == blockedFrom.end() || t < it->second;
    }
    // First tick from which the agent may stay on `goal` for good.
    uint32_t goalFrom(uint32_t goal) const {
        if (blockedFrom.count(goal)) return UINT32_MAX;
        uint32_t t0 = 0;
        for (auto it = vertex.begin(); it != vertex.end(); ++it) if (it->second == goal) t0 = std::max(t0, it->first + 1);
        return t0;
    }
};

// Space-time A* for one agent. field: gridIntegrationField toward the agent's goal (with the same links).
inline MapfPath mapfSpaceTimeAStar(const NavGrid& g, const GridLinks* links, const MapfAgent& ag, const std::vector<uint32_t>& field,
                                   const MapfConstraints& cons, const MapfConfig& cfg) {
    MapfPath out;
    if (ag.start >= g.cells() || ag.goal >= g.cells() || !g.cost[ag.start] || !g.cost[ag.goal] || field[ag.start] == kGridInfinity) return out;
    if (!cons.cellFree(ag.start, 0)) return out;
    const uint32_t goalFrom = cons.goalFrom(ag.goal);
    if (goalFrom == UINT32_MAX) return out;
    const uint32_t maxTime = cfg.maxTime ? cfg.maxTime : cons.lastTick + 2 * g.cells();
    struct Node { uint32_t cell, t; uint64_t g; int32_t parent; };
    std::vector<Node> nodes;
    std::unordered_map<uint64_t, uint32_t> index;   // (t << 32 | cell) -> node
    struct QE { uint64_t f; uint32_t h, t, cell, id; };
    auto cmp = [](const QE& a, const QE& b) { return std::tie(a.f, a.h, a.t, a.cell, a.id) > std::tie(b.f, b.h, b.t, b.cell, b.id); };
    SearchFrontier<QE, decltype(cmp)> open(cmp);
    auto push = [&](uint32_t cell, uint32_t t, uint64_t gc, int32_t parent) {
        const uint64_t key = (uint64_t(t) << 32) | cell;
        auto it = index.find(key);
        if (it != index.end()) {
            Node& n = nodes[it->second];
            if (gc >= n.g) return;
            n.g = gc; n.parent = parent;
            open.push({gc + field[cell], field[cell], t, cell, it->second});
            return;
        }
        const uint32_t id = uint32_t(nodes.size());
        nodes.push_back({cell, t, gc, parent});
        index.emplace(key, id);
        open.push({gc + field[cell], field[cell], t, cell, id});
    };
    push(ag.start, 0, 0, -1);
    uint32_t expansions = 0;
    int32_t found = -1;
    while (!open.empty()) {
        const QE e = open.top(); open.pop();
        const Node cur = nodes[e.id];
        if (e.f != cur.g + field[cur.cell]) continue;   // stale
        if (cur.cell == ag.goal && cur.t >= goalFrom) { found = int32_t(e.id); break; }
        if (++expansions > cfg.maxExpansions) break;
        if (cur.t >= maxTime) continue;
        const uint32_t u = cur.cell, t1 = cur.t + 1;
        if (cons.cellFree(u, t1)) push(u, t1, cur.g + cfg.waitCost, int32_t(e.id));   // wait
        for (int k = 0; k < 8; ++k) {
            uint32_t c = 0;
            const int32_t v = g.step(u, k, c);
            if (v < 0 || field[uint32_t(v)] == kGridInfinity || !cons.cellFree(uint32_t(v), t1) || cons.swap.count({cur.t, u, uint32_t(v)})) continue;
            push(uint32_t(v), t1, cur.g + c, int32_t(e.id));
        }
        if (links) links->forOut(u, [&](uint32_t le) {
            const auto& x = links->edge(le);
            if (!links->enabled(le) || !g.cost[x.to] || field[x.to] == kGridInfinity) return;
            const uint32_t ta = cur.t + links->ticks(le);
            if (ta > maxTime || !cons.cellFree(x.to, ta) || cons.swap.count({cur.t, u, x.to})) return;
            push(x.to, ta, cur.g + x.cost, int32_t(e.id));
        });
    }
    if (found < 0) return out;
    std::vector<uint32_t> chain;
    for (int32_t id = found; id >= 0; id = nodes[size_t(id)].parent) chain.push_back(uint32_t(id));
    std::reverse(chain.begin(), chain.end());
    for (size_t i = 0; i < chain.size(); ++i) {
        const Node& n = nodes[chain[i]];
        if (i) for (uint32_t t = nodes[chain[i - 1]].t + 1; t < n.t; ++t) out.cells.push_back(kMapfTransit);
        out.cells.push_back(n.cell);
    }
    out.cost = nodes[size_t(found)].g;
    return out;
}

namespace mapf_detail {
inline std::vector<std::vector<uint32_t>> fields(const NavGrid& g, const std::vector<MapfAgent>& agents, const GridLinks* links) {
    std::vector<std::vector<uint32_t>> f;
    std::map<uint32_t, size_t> byGoal;
    for (const auto& a : agents) {
        auto it = byGoal.find(a.goal);
        if (it != byGoal.end()) { f.push_back(f[it->second]); continue; }
        byGoal[a.goal] = f.size();
        f.push_back(a.goal < g.cells() ? gridIntegrationField(g, {a.goal}, links) : std::vector<uint32_t>(g.cells(), kGridInfinity));
    }
    return f;
}
} // namespace mapf_detail

// Prioritized planning: agent i avoids the paths of agents 0..i-1 (cells, swaps, and their goals after arrival).
inline MapfResult cooperativeAStar(const NavGrid& g, const std::vector<MapfAgent>& agents, const GridLinks* links = nullptr, const MapfConfig& cfg = {}) {
    MapfResult r;
    const auto fields = mapf_detail::fields(g, agents, links);
    MapfConstraints res;
    r.solved = true;
    for (size_t i = 0; i < agents.size(); ++i) {
        MapfPath p = mapfSpaceTimeAStar(g, links, agents[i], fields[i], res, cfg);
        ++r.searches;
        if (p.cells.empty()) { r.solved = false; r.paths.push_back(p); continue; }
        // A later agent must not end on a cell this one still crosses: reserved ticks on its goal are checked by goalFrom.
        for (uint32_t t = 0; t < p.cells.size(); ++t) {
            const uint32_t c = p.cells[t];
            if (c == kMapfTransit) continue;
            if (t + 1 == p.cells.size()) res.addBlockedFrom(c, t);
            else res.addVertex(c, t);
            if (t + 1 < p.cells.size() && p.cells[t + 1] != kMapfTransit && p.cells[t + 1] != c) res.addSwap(p.cells[t + 1], c, t);
        }
        r.cost += p.cost;
        r.paths.push_back(std::move(p));
    }
    return r;
}

// Conflict-based search.
inline MapfResult conflictBasedSearch(const NavGrid& g, const std::vector<MapfAgent>& agents, const GridLinks* links = nullptr, const MapfConfig& cfg = {}) {
    MapfResult r;
    const auto fields = mapf_detail::fields(g, agents, links);
    struct Con { uint32_t agent; uint8_t kind; uint32_t cell, cell2, t; };
    struct CNode { std::vector<Con> cons; std::vector<MapfPath> paths; uint64_t cost = 0; };
    std::vector<CNode> tree;
    auto constraintsOf = [&](const std::vector<Con>& cs, uint32_t agent) {
        MapfConstraints m;
        for (const Con& c : cs) {
            if (c.agent != agent) continue;
            if (c.kind == kMapfVertex) m.addVertex(c.cell, c.t);
            else m.addSwap(c.cell, c.cell2, c.t);
        }
        return m;
    };
    CNode root;
    for (uint32_t i = 0; i < agents.size(); ++i) {
        MapfPath p = mapfSpaceTimeAStar(g, links, agents[i], fields[i], MapfConstraints{}, cfg);
        ++r.searches;
        if (p.cells.empty()) { r.paths.assign(agents.size(), MapfPath{}); return r; }
        root.cost += p.cost;
        root.paths.push_back(std::move(p));
    }
    struct QE { uint64_t cost; uint32_t id; };
    auto cmp = [](const QE& a, const QE& b) { return a.cost != b.cost ? a.cost > b.cost : a.id > b.id; };
    SearchFrontier<QE, decltype(cmp)> open(cmp);
    tree.push_back(std::move(root));
    open.push({tree[0].cost, 0});
    while (!open.empty()) {
        const QE e = open.top(); open.pop();
        if (r.nodes >= cfg.maxNodes) break;
        ++r.nodes;
        const MapfConflict c = mapfFirstConflict(tree[e.id].paths);
        if (c.kind == kMapfNone) {
            r.solved = true; r.paths = tree[e.id].paths; r.cost = tree[e.id].cost;
            return r;
        }
        for (int side = 0; side < 2; ++side) {
            const uint32_t agent = side ? c.b : c.a;
            Con con{agent, c.kind, c.cell, c.cell2, c.t};
            if (c.kind == kMapfSwap && side) std::swap(con.cell, con.cell2);   // b moves cell2 -> cell
            CNode child;
            child.cons = tree[e.id].cons;
            child.cons.push_back(con);
            MapfPath p = mapfSpaceTimeAStar(g, links, agents[agent], fields[agent], constraintsOf(child.cons, agent), cfg);
            ++r.searches;
            if (p.cells.empty()) continue;
            child.paths = tree[e.id].paths;
            child.cost = tree[e.id].cost - child.paths[agent].cost + p.cost;
            child.paths[agent] = std::move(p);
            const uint32_t id = uint32_t(tree.size());
            const uint64_t cost = child.cost;
            tree.push_back(std::move(child));
            open.push({cost, id});
        }
        tree[e.id].paths.clear(); tree[e.id].paths.shrink_to_fit();   // expanded: children hold their own copies
    }
    r.paths.assign(agents.size(), MapfPath{});
    return r;
}

} // namespace aiverse::nav
