// Hierarchical path search over a sparse navigation volume (NAV stage 3a): HPA* on SparseNavVolume, for large sparse
// 3D spaces (open air with a few obstacles, caves in rock) where a dense grid search cannot even allocate its arrays.
//
// Clusters are the volume's 8x8x8 bricks. Why bricks and not 2x2x2 brick groups: the brick is the block the volume
// stores and changes, so an update rebuilds exactly the changed bricks and their 26 neighbours; a mixed brick's
// intra-cluster Dijkstra runs over 512 voxels (4096 for a group: 8x the work per entrance and many more entrances per
// cluster); a GPU thread per cluster then fits its scratch easily. Open space is not paid per brick anyway (below).
//
// Brick kinds (bounds included, voxels outside [lo, hi) are solid): Empty (no free voxel), FreeBox (every in-bounds
// voxel free: a free box, convex for the 26-neighbour steps), Mixed. Steps, costs and the corner rule are those of
// VolumeNavigation.h: 26 neighbours, 10 / 14 / 17, a diagonal step needs every single-axis neighbour free (directed:
// the rule is checked from the source voxel).
//
// Entrances (abstract nodes are voxels). For two bricks A, B at one of the 26 offsets o:
//  - closed form when both are FreeBox (face) or every brick of the 2x2 / 2x2x2 block they span is FreeBox (edge /
//    corner): one crossing a -> a + o, a = the boundary voxel of A at the centre of the in-bounds range on the free
//    axes ((r0 + r1 - 1) >> 1). Free space thus costs O(1) per brick and the abstract metric over free bricks is the
//    octile metric itself (straight, edge and corner crossings), so long open-space queries stay tight;
//  - otherwise every legal crossing step p -> p + d (d agrees with o on its non-zero axes) is grouped per direction d
//    into components of 6-adjacent boundary voxels; each component gives one crossing at its most central voxel
//    (sum |2u - 7| over the free axes, ties lowest local index). On a face, a diagonal component is dropped when
//    p + n and p + d are 6-connected inside the other brick (the straight crossing then covers it). Each chosen step
//    also adds its reverse when that is legal. Completeness: every legal path maps to an abstract path (components
//    chain free voxels on both sides; dropped components and skipped blocks are covered by straight crossings).
// Cluster data (nodes = entrance voxels + free link anchors, sorted by local index; crossing steps per node; a k x k
// directed cost table: octile in a FreeBox, Dijkstra over the brick otherwise) is a pure function of the 27 bricks
// around the cluster. Clusters next to stored bricks or holding anchors are cached; every other brick is a FreeBox
// whose data is evaluated in closed form on demand, so build cost is proportional to the stored bricks, never to the
// bounds (at most 27 cached clusters per stored brick, whatever the bounds).
//
// Search: A* over voxel-keyed abstract nodes (start, entrances, anchors, goal) with keys (f, h, node id), node ids in
// insertion order (identical on the GPU twin), f = g + h + (h >> inflateShift) (default 6; 0 = plain A*: the octile
// metric has whole volumes of equal-cost detours, which plain A* expands entirely once the optimum exceeds the
// heuristic by a little, e.g. 190k expansions vs 439 for a 500-voxel open-air query past obstacles). Expansion
// relaxes the cluster's nodes in table order, then the goal, then the node's crossing steps, then its enabled links.
// Heuristic: octile, or LinkHeuristic over it with links.
// Refinement: a FreeBox segment walks every differing axis at once (octile-optimal); a Mixed segment runs A* inside
// the brick (keys (f, h, local), relax order dz, dy, dx). The refined cost equals the abstract cost exactly.
// Guarantee: valid paths (every voxel free, no corner cut, links enabled) whose cost is the optimum of the abstract
// graph with inflateShift 0, and at most (1 + 2^-inflateShift) times it otherwise. HPA* is not optimal against the
// voxel optimum (entrances are representatives), but it finds a path exactly when one exists (within the expansion
// budget). An unreachable goal in an open (free) background explores open space until the budget ends: bound
// maxExpanded for such queries.
//
// Off-mesh links: GridLinks node ids are ANCHOR ids: build(volume, anchors) takes the anchor voxels, anchor i is
// GridLinks node i (unique, in bounds). Free anchors are abstract nodes of their brick; a link edge leaves an anchor
// node for the target anchor's voxel when the link is enabled and that voxel is free. Paths report viaLink per voxel
// (link index + 1). Incremental update: update(newVolume, changedBricks) recomputes the cached clusters within one
// brick of a change (sparseNavChangedBricks finds the changed keys); the result equals a full build.
// GPU twin: GpuSparseVolumeHierarchy.h (intra-cluster costs, one thread per cluster; queries, one thread each).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <vector>
#include "BestFirstSearch.h"
#include "GridLinks.h"
#include "SparseNavVolume.h"
#include "VolumeNavigation.h"

namespace aiverse::nav {

inline constexpr uint32_t kSparseInf = 0xffffffffu;
inline constexpr uint32_t kSparseNoAnchor = 0xffffffffu;
enum class SparseBrickKind : uint8_t { Empty = 0, FreeBox = 1, Mixed = 2 };

struct SparseCrossStep { NavVoxel to{}; uint32_t cost = 0; };
struct SparseCluster {
    NavVoxel key{};
    SparseBrickKind kind = SparseBrickKind::Empty;
    std::vector<uint16_t> nodes;            // sorted local indices (entrances and free anchors)
    std::vector<uint32_t> anchor;           // per node: anchor id or kSparseNoAnchor
    std::vector<uint32_t> crossFirst;       // per node + 1: CSR into cross
    std::vector<SparseCrossStep> cross;     // crossing steps out of the node, sorted by target voxel
    std::vector<uint32_t> dist;             // k x k: node i -> node j inside the brick (kSparseInf: none)
    bool operator==(const SparseCluster& o) const {
        auto crossEq = [&] {
            if (cross.size() != o.cross.size()) return false;
            for (size_t i = 0; i < cross.size(); ++i) if (cross[i].to != o.cross[i].to || cross[i].cost != o.cross[i].cost) return false;
            return true;
        };
        return key == o.key && kind == o.kind && nodes == o.nodes && anchor == o.anchor && crossFirst == o.crossFirst && crossEq() && dist == o.dist;
    }
};
struct SparseHierarchyPath {
    bool found = false;
    uint32_t cost = 0, expanded = 0;
    uint32_t touched = 0;               // abstract nodes created by the search (GPU scratch sizing)
    std::vector<NavVoxel> abstract;     // start, entrance / anchor voxels, goal
    std::vector<NavVoxel> voxels;       // refined 26-neighbour path (link steps are single entries)
    std::vector<uint32_t> viaLink;      // per voxel: link index + 1 used to enter it, 0 otherwise
};

namespace sparse_hier_detail {
inline const std::array<NavVoxel, 26>& offsets() {
    static const std::array<NavVoxel, 26> o = [] {
        std::array<NavVoxel, 26> r{};
        size_t k = 0;
        for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy || dz) r[k++] = {dx, dy, dz};
        return r;
    }();
    return o;
}
inline int axesOf(NavVoxel d) { return (d[0] != 0) + (d[1] != 0) + (d[2] != 0); }
inline uint32_t stepCost(int axes) { return axes == 1 ? 10u : axes == 2 ? 14u : 17u; }
inline NavVoxel add(NavVoxel a, NavVoxel b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline NavVoxel sub(NavVoxel a, NavVoxel b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline uint32_t octile(NavVoxel a, NavVoxel b) { return uint32_t(volumeOctile({a[0], a[1], a[2]}, {b[0], b[1], b[2]})); }
inline uint32_t offsetIndex(NavVoxel o) { return uint32_t((o[0] + 1) + 3 * ((o[1] + 1) + 3 * (o[2] + 1))); }   // 0..26, 13 = centre
inline NavVoxel brickOrigin(NavVoxel key) { return {key[0] * kNavBrick, key[1] * kNavBrick, key[2] * kNavBrick}; }

// In-bounds voxel range of a brick along axis a: [r0, r1) (empty when r0 >= r1).
inline void brickRange(const SparseNavVolume& v, NavVoxel key, int a, int32_t& r0, int32_t& r1) {
    r0 = std::max(v.lo[size_t(a)], key[size_t(a)] * kNavBrick);
    r1 = std::min(v.hi[size_t(a)], key[size_t(a)] * kNavBrick + kNavBrick);
}
inline SparseBrickKind brickKind(const SparseNavVolume& v, NavVoxel key) {
    int32_t r0[3], r1[3];
    bool full = true;
    for (int a = 0; a < 3; ++a) {
        brickRange(v, key, a, r0[a], r1[a]);
        if (r0[a] >= r1[a]) return SparseBrickKind::Empty;
        full = full && r1[a] - r0[a] == kNavBrick;
    }
    const NavBrickState s = v.brickState(key);
    if (s == NavBrickState::Solid) return SparseBrickKind::Empty;
    if (s == NavBrickState::Free) return SparseBrickKind::FreeBox;
    if (full) return SparseBrickKind::Mixed;
    uint32_t freeN = 0, solidN = 0;
    for (int32_t z = r0[2]; z < r1[2]; ++z) for (int32_t y = r0[1]; y < r1[1]; ++y) for (int32_t x = r0[0]; x < r1[0]; ++x)
        (v.solid(x, y, z) ? solidN : freeN) += 1;
    return freeN == 0 ? SparseBrickKind::Empty : solidN == 0 ? SparseBrickKind::FreeBox : SparseBrickKind::Mixed;
}

// Solidity of the 24^3 voxels of the 27 bricks around a cluster (bit set = solid), read through the volume once.
struct Window {
    NavVoxel base{};
    std::vector<uint64_t> bits;
    const SparseNavVolume* vol = nullptr;
    void build(const SparseNavVolume& v, NavVoxel key) {
        vol = &v;
        base = brickOrigin(sub(key, {1, 1, 1}));
        bits.assign(24 * 24 * 24 / 64, 0);
        for (int32_t bz = 0; bz < 3; ++bz) for (int32_t by = 0; by < 3; ++by) for (int32_t bx = 0; bx < 3; ++bx) {
            const NavVoxel k = add(sub(key, {1, 1, 1}), {bx, by, bz});
            const int64_t b = v.findBrick(k);
            const NavBrickState s = b < 0 ? (v.backgroundSolid ? NavBrickState::Solid : NavBrickState::Free) : v.states[size_t(b)];
            for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
                const NavVoxel p = navVoxelOf(k, l);
                bool solid = !v.inside(p);
                if (!solid) {
                    if (s == NavBrickState::Mixed) solid = (v.masks[v.maskOffset[size_t(b)] + (l >> 5)] >> (l & 31u)) & 1u;
                    else solid = s == NavBrickState::Solid;
                }
                if (solid) {
                    const uint32_t i = uint32_t(p[0] - base[0]) + 24u * (uint32_t(p[1] - base[1]) + 24u * uint32_t(p[2] - base[2]));
                    bits[i >> 6] |= uint64_t(1) << (i & 63u);
                }
            }
        }
    }
    bool solid(NavVoxel p) const {
        const int32_t x = p[0] - base[0], y = p[1] - base[1], z = p[2] - base[2];
        if (x < 0 || y < 0 || z < 0 || x >= 24 || y >= 24 || z >= 24) return vol->solid(p);
        const uint32_t i = uint32_t(x) + 24u * (uint32_t(y) + 24u * uint32_t(z));
        return (bits[i >> 6] >> (i & 63u)) & 1u;
    }
    // VolumeNavigation's step rule from p along d.
    bool legal(NavVoxel p, NavVoxel d) const {
        if (solid(p) || solid(add(p, d))) return false;
        if (axesOf(d) == 1) return true;
        for (int a = 0; a < 3; ++a) {
            if (!d[size_t(a)]) continue;
            NavVoxel q = p; q[size_t(a)] += d[size_t(a)];
            if (solid(q)) return false;
        }
        return true;
    }
};

// 6-connected components of the free voxels of a brick (0 = solid).
inline std::array<uint16_t, kNavBrickVoxels> brickLabels(const Window& w, NavVoxel key) {
    std::array<uint16_t, kNavBrickVoxels> lab{};
    uint16_t next = 0;
    std::vector<uint32_t> stack;
    for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
        if (lab[l] || w.solid(navVoxelOf(key, l))) continue;
        lab[l] = ++next;
        stack.assign(1, l);
        while (!stack.empty()) {
            const uint32_t u = stack.back(); stack.pop_back();
            const int32_t c[3] = {int32_t(u & 7u), int32_t((u >> 3) & 7u), int32_t(u >> 6)};
            for (int a = 0; a < 3; ++a) for (int s = -1; s <= 1; s += 2) {
                int32_t n[3] = {c[0], c[1], c[2]};
                n[a] += s;
                if (n[a] < 0 || n[a] > 7) continue;
                const uint32_t v = uint32_t(n[0]) + 8u * (uint32_t(n[1]) + 8u * uint32_t(n[2]));
                if (lab[v] || w.solid(navVoxelOf(key, v))) continue;
                lab[v] = next;
                stack.push_back(v);
            }
        }
    }
    return lab;
}

struct Step { NavVoxel from{}, to{}; uint32_t cost = 0; auto operator<=>(const Step&) const = default; };

// Chosen crossing steps between bricks a < b (both directions), sorted and unique. The window must cover the block.
inline std::vector<Step> pairSteps(const Window& w, NavVoxel A, NavVoxel B) {
    std::vector<Step> out;
    for (int side = 0; side < 2; ++side) {
        const NavVoxel P = side ? B : A, Q = side ? A : B, o = sub(Q, P);
        const bool face = axesOf(o) == 1;
        std::array<uint16_t, kNavBrickVoxels> labQ{};
        bool haveLab = false;
        std::vector<uint32_t> layer;
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
            const int32_t c[3] = {int32_t(l & 7u), int32_t((l >> 3) & 7u), int32_t(l >> 6)};
            bool on = true;
            for (int a = 0; a < 3; ++a) if (o[size_t(a)] && c[a] != (o[size_t(a)] > 0 ? 7 : 0)) on = false;
            if (on) layer.push_back(l);
        }
        for (const NavVoxel& d : offsets()) {
            bool agrees = true;
            for (int a = 0; a < 3; ++a) if (o[size_t(a)] && d[size_t(a)] != o[size_t(a)]) agrees = false;
            if (!agrees) continue;
            std::array<uint8_t, kNavBrickVoxels> in{}, seen{};
            for (uint32_t l : layer) {
                const NavVoxel p = navVoxelOf(P, l), q = add(p, d);
                if (navBrickOf(q) == Q && w.legal(p, d)) in[l] = 1;
            }
            const bool diagonal = axesOf(d) > axesOf(o);
            std::vector<uint32_t> stack;
            for (uint32_t l : layer) {
                if (!in[l] || seen[l]) continue;
                uint32_t rep = l, repC = 0xffffffffu;
                seen[l] = 1;
                stack.assign(1, l);
                while (!stack.empty()) {
                    const uint32_t u = stack.back(); stack.pop_back();
                    const int32_t c[3] = {int32_t(u & 7u), int32_t((u >> 3) & 7u), int32_t(u >> 6)};
                    uint32_t cen = 0;
                    for (int a = 0; a < 3; ++a) if (!o[size_t(a)]) cen += uint32_t(std::abs(2 * c[a] - 7));
                    if (cen < repC || (cen == repC && u < rep)) { rep = u; repC = cen; }
                    for (int a = 0; a < 3; ++a) {
                        if (o[size_t(a)]) continue;
                        for (int s = -1; s <= 1; s += 2) {
                            int32_t n[3] = {c[0], c[1], c[2]};
                            n[a] += s;
                            if (n[a] < 0 || n[a] > 7) continue;
                            const uint32_t v = uint32_t(n[0]) + 8u * (uint32_t(n[1]) + 8u * uint32_t(n[2]));
                            if (!in[v] || seen[v]) continue;
                            seen[v] = 1;
                            stack.push_back(v);
                        }
                    }
                }
                const NavVoxel p = navVoxelOf(P, rep), q = add(p, d);
                if (face && diagonal) {
                    if (!haveLab) { labQ = brickLabels(w, Q); haveLab = true; }
                    if (labQ[navLocalIndex(add(p, o))] == labQ[navLocalIndex(q)]) continue;
                }
                out.push_back({p, q, stepCost(axesOf(d))});
            }
        }
    }
    const size_t n = out.size();
    for (size_t i = 0; i < n; ++i) {
        const Step s = out[i];
        if (w.legal(s.to, sub(s.from, s.to))) out.push_back({s.to, s.from, s.cost});
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Closed-form crossing of a FreeBox brick toward offset o (both sides free boxes): the boundary voxel at the centre of
// the in-bounds range on the free axes.
inline NavVoxel closedEntrance(const SparseNavVolume& v, NavVoxel key, NavVoxel o) {
    NavVoxel a{};
    for (int i = 0; i < 3; ++i) {
        int32_t r0, r1;
        brickRange(v, key, i, r0, r1);
        a[size_t(i)] = o[size_t(i)] > 0 ? key[size_t(i)] * kNavBrick + kNavBrick - 1 : o[size_t(i)] < 0 ? key[size_t(i)] * kNavBrick : (r0 + r1 - 1) >> 1;
    }
    return a;
}

// Integer Dijkstra inside one brick from a local voxel (reverse: costs to it). Values per local index.
inline std::vector<uint32_t> brickDijkstra(const Window& w, NavVoxel key, uint32_t src, bool reverse) {
    std::vector<uint32_t> d(kNavBrickVoxels, kSparseInf);
    std::vector<std::pair<uint32_t, uint32_t>> seeds{{src, 0u}};
    integerDijkstra(d, seeds, [&](uint32_t u, auto&& visit) {
        const NavVoxel pu = navVoxelOf(key, u);
        for (const NavVoxel& dd : offsets()) {
            if (!reverse) {
                const NavVoxel q = add(pu, dd);
                if (navBrickOf(q) == key && w.legal(pu, dd)) visit(navLocalIndex(q), stepCost(axesOf(dd)));
            } else {
                const NavVoxel q = sub(pu, dd);
                if (navBrickOf(q) == key && w.legal(q, dd)) visit(navLocalIndex(q), stepCost(axesOf(dd)));
            }
        }
    });
    return d;
}

// A* inside one brick from a to b (keys (f, h, local), relax in offset order); appends the voxels after a.
inline bool brickRefine(const Window& w, NavVoxel key, NavVoxel a, NavVoxel b, std::vector<NavVoxel>& out) {
    std::vector<uint32_t> g(kNavBrickVoxels, kSparseInf), par(kNavBrickVoxels, kSparseInf);
    const uint32_t s = navLocalIndex(a), t = navLocalIndex(b);
    using E = std::tuple<uint32_t, uint32_t, uint32_t>;
    SearchFrontier<E> open;
    g[s] = 0;
    open.push({octile(a, b), octile(a, b), s});
    bool found = false;
    runBestFirstSearch(open, [&](const E& e) {
        const auto [f, h, u] = e;
        if (f != g[u] + h) return SearchStep::Skip;
        if (u == t) { found = true; return SearchStep::Stop; }
        return SearchStep::Expand;
    }, [&](const E& e, auto& fr) {
        const uint32_t u = std::get<2>(e);
        const NavVoxel pu = navVoxelOf(key, u);
        for (const NavVoxel& d : offsets()) {
            const NavVoxel q = add(pu, d);
            if (navBrickOf(q) != key || !w.legal(pu, d)) continue;
            const uint32_t v = navLocalIndex(q), ng = g[u] + stepCost(axesOf(d));
            if (ng >= g[v]) continue;
            g[v] = ng; par[v] = u;
            const uint32_t h = octile(q, b);
            fr.push({ng + h, h, v});
        }
    });
    if (!found) return false;
    std::vector<NavVoxel> seg;
    for (uint32_t c = t; c != s; c = par[c]) seg.push_back(navVoxelOf(key, c));
    out.insert(out.end(), seg.rbegin(), seg.rend());
    return true;
}
// Octile walk in a free box: every differing axis at once.
inline void freeRefine(NavVoxel a, NavVoxel b, std::vector<NavVoxel>& out) {
    while (a != b) {
        for (int i = 0; i < 3; ++i) a[size_t(i)] += a[size_t(i)] < b[size_t(i)] ? 1 : a[size_t(i)] > b[size_t(i)] ? -1 : 0;
        out.push_back(a);
    }
}
} // namespace sparse_hier_detail

// Bricks whose content differs between two volumes with the same bounds and background (absent = background).
inline std::vector<NavVoxel> sparseNavChangedBricks(const SparseNavVolume& a, const SparseNavVolume& b) {
    std::vector<NavVoxel> out;
    auto maskOf = [](const SparseNavVolume& v, size_t i, uint32_t w) { return v.states[i] == NavBrickState::Mixed ? v.masks[v.maskOffset[i] + w] : 0u; };
    size_t i = 0, j = 0;
    while (i < a.keys.size() || j < b.keys.size()) {
        if (j >= b.keys.size() || (i < a.keys.size() && a.keys[i] < b.keys[j])) { out.push_back(a.keys[i++]); continue; }
        if (i >= a.keys.size() || b.keys[j] < a.keys[i]) { out.push_back(b.keys[j++]); continue; }
        bool same = a.states[i] == b.states[j];
        for (uint32_t w = 0; same && w < kNavBrickMaskWords; ++w) same = maskOf(a, i, w) == maskOf(b, j, w);
        if (!same) out.push_back(a.keys[i]);
        ++i; ++j;
    }
    return out;
}

class SparseVolumeHierarchy {
    SparseNavVolume vol_;
    std::vector<NavVoxel> anchors_;                          // anchor id -> voxel
    std::vector<std::pair<NavVoxel, uint32_t>> anchorIndex_; // sorted (voxel, id)
    std::vector<SparseCluster> clusters_;                    // cached, sorted by key

    // Cached cluster keys: stored bricks, their 26 neighbours and the anchors' bricks (sorted, unique). Every other
    // brick is absent with only absent neighbours, so its data is closed form.
    std::vector<NavVoxel> candidates() const {
        std::vector<NavVoxel> k;
        k.reserve(vol_.keys.size() * 27 + anchors_.size());
        for (const NavVoxel& b : vol_.keys)
            for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dy = -1; dy <= 1; ++dy) for (int32_t dx = -1; dx <= 1; ++dx)
                k.push_back(sparse_hier_detail::add(b, {dx, dy, dz}));
        for (const NavVoxel& a : anchors_) k.push_back(navBrickOf(a));
        std::sort(k.begin(), k.end());
        k.erase(std::unique(k.begin(), k.end()), k.end());
        return k;
    }

public:
    static constexpr uint32_t kDefaultMaxExpanded = 1u << 20;
    static constexpr uint32_t kDefaultInflateShift = 6;   // cost within 1/64 of the abstract optimum (0: exact)
    const SparseNavVolume& volume() const { return vol_; }
    const std::vector<NavVoxel>& anchors() const { return anchors_; }
    const std::vector<SparseCluster>& clusters() const { return clusters_; }

    // anchors: GridLinks node i = anchors[i]; unique voxels inside the bounds. False (and empty) when invalid.
    bool build(const SparseNavVolume& v, std::vector<NavVoxel> anchors = {}) {
        vol_ = v; clusters_.clear(); anchors_.clear(); anchorIndex_.clear();
        for (uint32_t i = 0; i < anchors.size(); ++i) {
            if (!v.inside(anchors[i])) return false;
            anchorIndex_.push_back({anchors[i], i});
        }
        std::sort(anchorIndex_.begin(), anchorIndex_.end());
        for (size_t i = 1; i < anchorIndex_.size(); ++i) if (anchorIndex_[i].first == anchorIndex_[i - 1].first) { anchorIndex_.clear(); return false; }
        anchors_ = std::move(anchors);
        for (const NavVoxel& k : candidates()) {
            SparseCluster c = computeCluster(k);
            if (c.kind != SparseBrickKind::Empty) clusters_.push_back(std::move(c));
        }
        return true;
    }
    // New content with the same bounds, background and anchors; changedBricks: keys whose content changed (any order).
    void update(const SparseNavVolume& v, std::span<const NavVoxel> changedBricks) {
        if (v.lo != vol_.lo || v.hi != vol_.hi || v.backgroundSolid != vol_.backgroundSolid) { build(v, anchors_); return; }
        vol_ = v;
        std::vector<NavVoxel> affected;
        for (const NavVoxel& k : changedBricks)
            for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dy = -1; dy <= 1; ++dy) for (int32_t dx = -1; dx <= 1; ++dx)
                affected.push_back(sparse_hier_detail::add(k, {dx, dy, dz}));
        std::sort(affected.begin(), affected.end());
        affected.erase(std::unique(affected.begin(), affected.end()), affected.end());
        std::vector<SparseCluster> next;
        for (const NavVoxel& k : candidates()) {
            const SparseCluster* old = cached(k);
            if (old && !std::binary_search(affected.begin(), affected.end(), k)) { next.push_back(*old); continue; }
            SparseCluster c = computeCluster(k);
            if (c.kind != SparseBrickKind::Empty) next.push_back(std::move(c));
        }
        clusters_ = std::move(next);
    }
    const SparseCluster* cached(NavVoxel key) const {
        auto it = std::lower_bound(clusters_.begin(), clusters_.end(), key, [](const SparseCluster& c, const NavVoxel& k) { return c.key < k; });
        return it != clusters_.end() && it->key == key ? &*it : nullptr;
    }
    // Cluster data of any brick: the cached copy, or the closed-form evaluation.
    SparseCluster cluster(NavVoxel key) const {
        if (const SparseCluster* c = cached(key)) return *c;
        return computeCluster(key);
    }
    uint32_t anchorAt(NavVoxel v) const {
        auto it = std::lower_bound(anchorIndex_.begin(), anchorIndex_.end(), std::pair<NavVoxel, uint32_t>{v, 0u});
        return it != anchorIndex_.end() && it->first == v ? it->second : kSparseNoAnchor;
    }
    // FNV-1a digest of every cached cluster (determinism / incremental checks).
    uint64_t digest() const {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t x) { h = (h ^ x) * 1099511628211ull; };
        for (const auto& c : clusters_) {
            for (int a = 0; a < 3; ++a) mix(uint64_t(uint32_t(c.key[size_t(a)])));
            mix(uint64_t(c.kind));
            for (size_t i = 0; i < c.nodes.size(); ++i) { mix(c.nodes[i]); mix(c.anchor[i]); }
            for (uint32_t f : c.crossFirst) mix(f);
            for (const auto& s : c.cross) { for (int a = 0; a < 3; ++a) mix(uint64_t(uint32_t(s.to[size_t(a)]))); mix(s.cost); }
            for (uint32_t d : c.dist) mix(d);
        }
        return h;
    }

    // The cluster data function (see the header comment).
    SparseCluster computeCluster(NavVoxel X) const {
        using namespace sparse_hier_detail;
        SparseCluster c;
        c.key = X;
        std::array<SparseBrickKind, 27> kinds{};
        for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dy = -1; dy <= 1; ++dy) for (int32_t dx = -1; dx <= 1; ++dx)
            kinds[offsetIndex({dx, dy, dz})] = brickKind(vol_, add(X, {dx, dy, dz}));
        c.kind = kinds[13];
        if (c.kind == SparseBrickKind::Empty) return c;
        std::optional<Window> win;
        auto window = [&]() -> const Window& { if (!win) { win.emplace(); win->build(vol_, X); } return *win; };
        std::vector<std::pair<uint32_t, SparseCrossStep>> steps;   // (local, step)
        std::vector<uint32_t> nodes;
        for (const NavVoxel& o : offsets()) {
            if (kinds[offsetIndex(o)] == SparseBrickKind::Empty) continue;
            bool closed = c.kind == SparseBrickKind::FreeBox;
            for (int32_t sz = std::min(0, o[2]); closed && sz <= std::max(0, o[2]); ++sz)
                for (int32_t sy = std::min(0, o[1]); closed && sy <= std::max(0, o[1]); ++sy)
                    for (int32_t sx = std::min(0, o[0]); closed && sx <= std::max(0, o[0]); ++sx)
                        if (kinds[offsetIndex({sx, sy, sz})] != SparseBrickKind::FreeBox) closed = false;
            if (closed) {
                const NavVoxel a = closedEntrance(vol_, X, o);
                nodes.push_back(navLocalIndex(a));
                steps.push_back({navLocalIndex(a), {add(a, o), stepCost(axesOf(o))}});
                continue;
            }
            const NavVoxel Y = add(X, o);
            for (const Step& s : pairSteps(window(), std::min(X, Y), std::max(X, Y))) {
                if (navBrickOf(s.from) == X) { nodes.push_back(navLocalIndex(s.from)); steps.push_back({navLocalIndex(s.from), {s.to, s.cost}}); }
                if (navBrickOf(s.to) == X) nodes.push_back(navLocalIndex(s.to));
            }
        }
        const NavVoxel base = brickOrigin(X);
        for (auto it = std::lower_bound(anchorIndex_.begin(), anchorIndex_.end(), std::pair<NavVoxel, uint32_t>{base, 0u});
             it != anchorIndex_.end() && it->first < add(base, {kNavBrick, 0, 0}); ++it) {
            if (navBrickOf(it->first) != X) continue;
            const bool solid = c.kind == SparseBrickKind::Mixed ? window().solid(it->first) : false;
            if (!solid) nodes.push_back(navLocalIndex(it->first));
        }
        std::sort(nodes.begin(), nodes.end());
        nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
        std::sort(steps.begin(), steps.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second.to < b.second.to;
        });
        const size_t k = nodes.size();
        c.nodes.assign(nodes.begin(), nodes.end());
        c.anchor.resize(k);
        c.crossFirst.assign(k + 1, 0);
        size_t si = 0;
        for (size_t i = 0; i < k; ++i) {
            c.anchor[i] = anchorAt(navVoxelOf(X, nodes[i]));
            c.crossFirst[i] = uint32_t(c.cross.size());
            for (; si < steps.size() && steps[si].first == nodes[i]; ++si) c.cross.push_back(steps[si].second);
        }
        c.crossFirst[k] = uint32_t(c.cross.size());
        c.dist.assign(k * k, kSparseInf);
        for (size_t i = 0; i < k; ++i) {
            if (c.kind == SparseBrickKind::FreeBox) {
                for (size_t j = 0; j < k; ++j) c.dist[i * k + j] = octile(navVoxelOf(X, nodes[i]), navVoxelOf(X, nodes[j]));
            } else {
                const auto d = brickDijkstra(window(), X, nodes[i], false);
                for (size_t j = 0; j < k; ++j) c.dist[i * k + j] = d[nodes[j]];
            }
        }
        return c;
    }

    // Path from voxel s to voxel g. nullopt: s or g solid / outside, or links whose node count is not the anchor count.
    // inflateShift k > 0 orders the open set by g + h + (h >> k) (weighted A*): the cost stays within (1 + 2^-k) of the
    // abstract optimum and open-space queries no longer expand the octile metric's plateau of equal-cost detours.
    std::optional<SparseHierarchyPath> findPath(NavVoxel s, NavVoxel g, const GridLinks* links = nullptr,
                                                uint32_t maxExpanded = kDefaultMaxExpanded,
                                                uint32_t inflateShift = kDefaultInflateShift) const {
        using namespace sparse_hier_detail;
        if (vol_.solid(s) || vol_.solid(g)) return std::nullopt;
        if (links && links->nodes() != anchors_.size()) return std::nullopt;
        if (links && links->empty()) links = nullptr;
        SparseHierarchyPath out;
        if (s == g) { out.found = true; out.abstract = {s}; out.voxels = {s}; out.viaLink = {0}; return out; }
        std::map<NavVoxel, SparseCluster> memo;
        auto clusterOf = [&](NavVoxel key) -> const SparseCluster& {
            if (const SparseCluster* c = cached(key)) return *c;
            auto it = memo.find(key);
            if (it == memo.end()) it = memo.emplace(key, computeCluster(key)).first;
            return it->second;
        };
        std::map<NavVoxel, Window> windows;
        auto windowOf = [&](NavVoxel key) -> const Window& {
            auto it = windows.find(key);
            if (it == windows.end()) { it = windows.emplace(key, Window{}).first; it->second.build(vol_, key); }
            return it->second;
        };
        auto nodeIndex = [](const SparseCluster& c, NavVoxel v) -> uint32_t {
            const uint16_t l = uint16_t(navLocalIndex(v));
            auto it = std::lower_bound(c.nodes.begin(), c.nodes.end(), l);
            return it != c.nodes.end() && *it == l ? uint32_t(it - c.nodes.begin()) : kSparseInf;
        };
        const NavVoxel ks = navBrickOf(s), kg = navBrickOf(g);
        const SparseCluster& Cs = clusterOf(ks);
        const SparseCluster& Cg = clusterOf(kg);
        const bool same = ks == kg;
        const bool gIsNode = nodeIndex(Cg, g) != kSparseInf;
        // start row: costs s -> nodes of Cs (then s -> g when they share the brick); goal column: nodes of Cg -> g
        std::vector<uint32_t> fromS(Cs.nodes.size() + 1, kSparseInf), toG(Cg.nodes.size(), kSparseInf);
        if (Cs.kind == SparseBrickKind::FreeBox) {
            for (size_t j = 0; j < Cs.nodes.size(); ++j) fromS[j] = octile(s, navVoxelOf(ks, Cs.nodes[j]));
            if (same) fromS.back() = octile(s, g);
        } else {
            const auto d = brickDijkstra(windowOf(ks), ks, navLocalIndex(s), false);
            for (size_t j = 0; j < Cs.nodes.size(); ++j) fromS[j] = d[Cs.nodes[j]];
            if (same) fromS.back() = d[navLocalIndex(g)];
        }
        if (Cg.kind == SparseBrickKind::FreeBox) {
            for (size_t j = 0; j < Cg.nodes.size(); ++j) toG[j] = octile(navVoxelOf(kg, Cg.nodes[j]), g);
        } else {
            const auto d = brickDijkstra(windowOf(kg), kg, navLocalIndex(g), true);
            for (size_t j = 0; j < Cg.nodes.size(); ++j) toG[j] = d[Cg.nodes[j]];
        }
        // heuristic: octile, or LinkHeuristic over it (ids: anchors, then goal A, then the probed voxel A + 1)
        const uint32_t A = uint32_t(anchors_.size());
        NavVoxel probe{};
        auto voxelOfId = [&](uint32_t id) { return id < A ? anchors_[id] : id == A ? g : probe; };
        auto base = [&](uint32_t a, uint32_t b) { return octile(voxelOfId(a), voxelOfId(b)); };
        LinkHeuristic lh;
        if (links) lh.target(links, A, base);
        auto heur = [&](NavVoxel v) -> uint32_t {
            if (!links) return octile(v, g);
            probe = v;
            return lh(A + 1, base);
        };
        auto key = [&](uint32_t gg, uint32_t hh) { return gg + hh + (inflateShift ? hh >> inflateShift : 0u); };
        struct Node { NavVoxel v; uint32_t g, h, parent, via; };
        std::vector<Node> table;
        std::map<NavVoxel, uint32_t> ids;
        struct QE { uint32_t f, h, id; bool operator>(const QE& o) const { return std::tie(f, h, id) > std::tie(o.f, o.h, o.id); } };
        SearchFrontier<QE> open;
        auto relax = [&](uint32_t from, NavVoxel to, uint32_t cost, uint32_t via) {
            if (cost == kSparseInf) return;
            const uint64_t ng64 = uint64_t(table[from].g) + cost;
            if (ng64 >= kSparseInf) return;
            const uint32_t ng = uint32_t(ng64);
            auto it = ids.find(to);
            uint32_t id;
            if (it == ids.end()) {
                id = uint32_t(table.size());
                ids.emplace(to, id);
                table.push_back({to, kSparseInf, heur(to), kSparseInf, 0});
            } else {
                id = it->second;
            }
            if (ng >= table[id].g) return;
            table[id].g = ng; table[id].parent = from; table[id].via = via;
            open.push({key(ng, table[id].h), table[id].h, id});
        };
        ids.emplace(s, 0);
        table.push_back({s, 0, heur(s), kSparseInf, 0});
        open.push({key(0, table[0].h), table[0].h, 0});
        uint32_t goalId = kSparseInf;
        runBestFirstSearch(open, [&](const QE& e) {
            const Node& n = table[e.id];
            if (e.f != key(n.g, n.h)) return SearchStep::Skip;
            if (n.v == g) { goalId = e.id; return SearchStep::Stop; }
            return ++out.expanded > maxExpanded ? SearchStep::Stop : SearchStep::Expand;
        }, [&](const QE& e, auto&) {
            const uint32_t u = e.id;
            const NavVoxel v = table[u].v, key = navBrickOf(v);
            const SparseCluster& C = clusterOf(key);
            const uint32_t i = nodeIndex(C, v);
            const size_t k = C.nodes.size();
            const bool isStart = u == 0;
            if (!isStart && i == kSparseInf) return;
            for (size_t j = 0; j < k; ++j) {
                if (j == i) continue;
                relax(u, navVoxelOf(key, C.nodes[j]), isStart ? fromS[j] : C.dist[size_t(i) * k + j], 0);
            }
            if (key == kg && !gIsNode) relax(u, g, isStart ? fromS.back() : toG[i], 0);
            if (i == kSparseInf) return;
            for (uint32_t x = C.crossFirst[i]; x < C.crossFirst[i + 1]; ++x) relax(u, C.cross[x].to, C.cross[x].cost, 0);
            if (links && C.anchor[i] != kSparseNoAnchor) links->forOut(C.anchor[i], [&](uint32_t ed) {
                const auto& x = links->edge(ed);
                if (!links->enabled(ed) || vol_.solid(anchors_[x.to])) return;
                relax(u, anchors_[x.to], x.cost, x.link + 1);
            });
        });
        out.touched = uint32_t(table.size());
        if (goalId == kSparseInf) return out;
        out.found = true;
        out.cost = table[goalId].g;
        std::vector<uint32_t> chain;
        for (uint32_t id = goalId; id != kSparseInf; id = table[id].parent) chain.push_back(id);
        std::reverse(chain.begin(), chain.end());
        out.voxels.push_back(s); out.viaLink.push_back(0); out.abstract.push_back(s);
        for (size_t n = 1; n < chain.size(); ++n) {
            const Node& a = table[chain[n - 1]];
            const Node& b = table[chain[n]];
            out.abstract.push_back(b.v);
            if (b.via) { out.voxels.push_back(b.v); out.viaLink.push_back(b.via); continue; }
            const NavVoxel key = navBrickOf(a.v);
            if (navBrickOf(b.v) != key) out.voxels.push_back(b.v);
            else if (clusterOf(key).kind == SparseBrickKind::FreeBox) freeRefine(a.v, b.v, out.voxels);
            else brickRefine(windowOf(key), key, a.v, b.v, out.voxels);
            out.viaLink.resize(out.voxels.size(), 0);
        }
        return out;
    }
};

} // namespace aiverse::nav
