// Any-angle paths in large sparse 3D volumes (NAV stage 3c): an exact integer line of sight that skips whole free
// bricks, Theta* and Lazy Theta* over the 26-neighbour voxel graph, off-mesh links and string pulling, all on the
// shared walkability source SparseNavVolume.h. GPU twin: GpuSparseVolumeAnyAngle.h (bit-identical).
//
// Line of sight (sparseLineWalk): the segment between the centres of voxels a and b, walked as a 3D DDA in exact
// integers. With d = b - a, the n-th crossing (n = 1..|d_k|) of a voxel face on axis k happens at the parameter
// t = (2n - 1) / (2 |d_k|); two crossings are compared by cross-multiplying in 64 bits. Every step takes the axes
// whose next crossing comes first; when several axes tie (the segment passes exactly through an edge or a corner)
// they are crossed together, so each step is one 26-neighbour move. A step is legal with exactly the rule of
// VolumeNavigation.h: the target is free and, for a move along two or three axes, the face neighbour along every
// moving axis is free (no corner cutting). The walk is clear when every step is legal and the start is free. So
// every 26-neighbour step of the graph is a clear segment, and a segment through a corner leaves the other edge
// voxels of that corner unchecked exactly like the graph's corner step. Like the graph, the test is directed
// (a -> b); for a corner crossing the reverse walk checks the opposite face neighbours.
// Brick skipping: while the current voxel lies in a Free brick (or an absent brick over a free background), every
// step whose target stays in that brick (clipped to the bounds) is legal, so the walk jumps in closed form to the
// last crossing before it leaves the box: with the exit crossing E_a on axis a (the earliest of the per-axis box
// exits), axis k has done floor(((2 E_a - 1) |d_k| + |d_a| - 1) / (2 |d_a|)) crossings (clamped to |d_k|). The
// exit step itself is a plain step. A step into a Solid brick fails on its first lookup. The result (clear, the
// voxel where it stopped, crossings done) equals the plain voxel-by-voxel walk with the same rule; the plain walk
// is the same function with skipping off (tests/libraries/nav_sparse_anyangle.cpp checks the equivalence).
//
// Costs: euclid(a, b) = floor(sqrt(100 * (dx^2 + dy^2 + dz^2))) in 64-bit integers, so the 26-neighbour steps cost
// 10 / 14 / 17 exactly as in VolumeNavigation.h; any-angle edges cost the same formula, link edges their own cost.
// Path costs are uint32 with saturation at kSparseAnyInfinity. Each segment rounds down on its own, so a path can
// cost up to one unit per segment more than a 26-neighbour path along the same line (same rule as GridAnyAngle.h).
// Search keys (f, h, key) with key = (x - lo.x) << 40 | (y - lo.y) << 20 | (z - lo.z), i.e. lexicographic voxel
// order; every bounds side is at most kSparseAnyAngleMaxSide. Heuristic: euclid to the goal, or with links the
// LinkHeuristic bound over euclid (GridLinks.h).
//
// Theta* (Nash et al.): a successor v of u takes u's parent when the parent sees v, else u. Lazy Theta* (Nash,
// Koenig, Tovey): successors always take u's parent; the line test runs once when a voxel is popped, and on failure
// the voxel takes the best closed predecessor (26 steps, then enabled link edges entering it). Off-mesh links
// (SparseVolumeLinks over GridLinks): enabled link edges are expanded after the 26 steps; a voxel reached over a
// link keeps the link source as its parent and its successors never shortcut across the link (a link edge is never
// replaced by a line of sight, in either search and in string pulling). Budget: at most maxExpanded voxels are
// expanded (the goal pop is not counted); when the budget runs out or the goal is unreachable the path leads to the
// expanded voxel nearest to the goal (smallest h, then smallest key) with partial = true, like VolumeNavigation.h.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "BestFirstSearch.h"
#include "GridLineOfSight.h"
#include "GridLinks.h"
#include "SparseNavVolume.h"

namespace aiverse::nav {

inline constexpr int32_t kSparseAnyAngleMaxSide = 1 << 20;   // per axis: keys fit 60 bits, 100 * d^2 fits 64 bits
inline constexpr uint32_t kSparseAnyInfinity = 0xffffffffu;
inline constexpr uint32_t kSparseAnyDefaultBudget = 1u << 20;

inline bool sparseAnyAngleBoundsOk(const SparseNavVolume& v) {
    for (int a = 0; a < 3; ++a) {
        const int64_t s = int64_t(v.hi[std::size_t(a)]) - v.lo[std::size_t(a)];
        if (s < 1 || s > kSparseAnyAngleMaxSide) return false;
    }
    return true;
}
inline uint64_t sparseVoxelKey(const SparseNavVolume& v, NavVoxel p) {
    return (uint64_t(uint32_t(p[0] - v.lo[0])) << 40) | (uint64_t(uint32_t(p[1] - v.lo[1])) << 20) | uint64_t(uint32_t(p[2] - v.lo[2]));
}
inline NavVoxel sparseVoxelOfKey(const SparseNavVolume& v, uint64_t k) {
    return {v.lo[0] + int32_t(k >> 40), v.lo[1] + int32_t((k >> 20) & 0xfffffu), v.lo[2] + int32_t(k & 0xfffffu)};
}
// floor(sqrt(x)), digit by digit (the GPU twin uses uIsqrt of GpuFixedPoint.h; the floor root is unique).
inline uint64_t sparseIsqrt64(uint64_t v) {
    uint64_t res = 0, bit = uint64_t(1) << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= res + bit) { v -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}
inline uint32_t sparseEuclid(NavVoxel a, NavVoxel b) {
    const uint64_t dx = uint64_t(std::llabs(int64_t(a[0]) - b[0])), dy = uint64_t(std::llabs(int64_t(a[1]) - b[1])), dz = uint64_t(std::llabs(int64_t(a[2]) - b[2]));
    return uint32_t(sparseIsqrt64(100u * (dx * dx + dy * dy + dz * dz)));
}
inline uint32_t sparseSatAdd(uint32_t a, uint32_t b) { return linkSatAdd(a, b); }

// One 26-neighbour move from c by (dx, dy, dz) with VolumeNavigation.h's rule (no corner cutting).
template <class Solid> bool sparseStepLegal(Solid&& solid, NavVoxel c, int dx, int dy, int dz) {
    if (solid(NavVoxel{c[0] + dx, c[1] + dy, c[2] + dz})) return false;
    const int axes = (dx != 0) + (dy != 0) + (dz != 0);
    if (axes > 1 && ((dx && solid(NavVoxel{c[0] + dx, c[1], c[2]})) || (dy && solid(NavVoxel{c[0], c[1] + dy, c[2]})) ||
                     (dz && solid(NavVoxel{c[0], c[1], c[2] + dz}))))
        return false;
    return true;
}

struct SparseLineResult {
    bool clear = false;
    NavVoxel stop{};          // last voxel reached legally (b when clear; a when a is solid)
    uint32_t crossings = 0;   // face crossings done (|dx| + |dy| + |dz| when clear)
    uint32_t steps = 0;       // plain steps taken
    uint32_t skips = 0;       // closed-form jumps through free bricks
};

namespace sparse_any_detail {
// The walk. freeBox(c, lo, hi) returns true when every voxel of the box [lo, hi) around c is free (skipping on);
// visit(voxel, skipped) is called for the start, every step target and every jump landing.
template <class Solid, class FreeBox, class Visit>
SparseLineResult walk(Solid&& solid, FreeBox&& freeBox, NavVoxel a, NavVoxel b, Visit&& visit) {
    SparseLineResult r;
    r.stop = a;
    if (solid(a)) return r;
    visit(a, false);
    int32_t sg[3];
    uint32_t ad[3], n[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) {
        const int64_t d = int64_t(b[std::size_t(k)]) - a[std::size_t(k)];
        sg[k] = d < 0 ? -1 : 1;
        ad[k] = uint32_t(d < 0 ? -d : d);
    }
    NavVoxel c = a;
    for (;;) {
        if (n[0] == ad[0] && n[1] == ad[1] && n[2] == ad[2]) { r.clear = true; r.stop = c; return r; }
        NavVoxel blo{}, bhi{};
        if (freeBox(c, blo, bhi)) {
            uint32_t E[3] = {0, 0, 0};
            int best = -1;
            for (int k = 0; k < 3; ++k) {
                if (!ad[k]) continue;
                const uint32_t m = sg[k] > 0 ? uint32_t(bhi[std::size_t(k)] - 1 - c[std::size_t(k)]) : uint32_t(c[std::size_t(k)] - blo[std::size_t(k)]);
                E[k] = n[k] + m + 1;
                if (E[k] > ad[k]) continue;
                if (best < 0 || uint64_t(2 * E[k] - 1) * ad[best] < uint64_t(2 * E[best] - 1) * ad[k]) best = k;
            }
            uint32_t nn[3];
            for (int k = 0; k < 3; ++k) {
                if (best < 0) nn[k] = ad[k];
                else if (k == best) nn[k] = E[k] - 1;
                else if (!ad[k]) nn[k] = 0;
                else nn[k] = uint32_t(std::min<uint64_t>(ad[k], (uint64_t(2 * E[best] - 1) * ad[k] + ad[best] - 1) / (2 * uint64_t(ad[best]))));
            }
            const uint32_t prog = (nn[0] - n[0]) + (nn[1] - n[1]) + (nn[2] - n[2]);
            if (prog) {
                r.crossings += prog;
                for (int k = 0; k < 3; ++k) { n[k] = nn[k]; c[std::size_t(k)] = a[std::size_t(k)] + sg[k] * int32_t(n[k]); }
                ++r.skips;
                visit(c, true);
            }
            if (best < 0) { r.clear = true; r.stop = c; return r; }
        }
        int best = -1;
        for (int k = 0; k < 3; ++k)
            if (n[k] < ad[k] && (best < 0 || uint64_t(2 * n[k] + 1) * ad[best] < uint64_t(2 * n[best] + 1) * ad[k])) best = k;
        int dl[3] = {0, 0, 0};
        for (int k = 0; k < 3; ++k)
            if (n[k] < ad[k] && (k == best || uint64_t(2 * n[k] + 1) * ad[best] == uint64_t(2 * n[best] + 1) * ad[k])) dl[k] = sg[k];
        if (!sparseStepLegal(solid, c, dl[0], dl[1], dl[2])) { r.stop = c; return r; }
        for (int k = 0; k < 3; ++k) if (dl[k]) { c[std::size_t(k)] += dl[k]; ++n[k]; ++r.crossings; }
        ++r.steps;
        visit(c, false);
    }
}
struct NoVisit { void operator()(NavVoxel, bool) const {} };
} // namespace sparse_any_detail

// Line of sight on a sparse volume (a, b voxels; outside the bounds is solid). skipBricks = false gives the plain
// voxel-by-voxel walk with the same rule (reference for tests and benchmarks).
template <class Visit>
SparseLineResult sparseLineWalk(const SparseNavVolume& v, NavVoxel a, NavVoxel b, bool skipBricks, Visit&& visit) {
    NavVoxel ck{};
    bool have = false;
    NavBrickState st = NavBrickState::Mixed;
    auto solid = [&](NavVoxel p) { return v.solid(p); };
    auto freeBox = [&](NavVoxel c, NavVoxel& lo, NavVoxel& hi) {
        if (!skipBricks) return false;
        const NavVoxel k = navBrickOf(c);
        if (!have || k != ck) { ck = k; have = true; st = v.brickState(k); }
        if (st != NavBrickState::Free) return false;
        for (int a = 0; a < 3; ++a) {
            lo[std::size_t(a)] = std::max(k[std::size_t(a)] * kNavBrick, v.lo[std::size_t(a)]);
            hi[std::size_t(a)] = std::min(k[std::size_t(a)] * kNavBrick + kNavBrick, v.hi[std::size_t(a)]);
        }
        return true;
    };
    return sparse_any_detail::walk(solid, freeBox, a, b, visit);
}
inline SparseLineResult sparseLineWalk(const SparseNavVolume& v, NavVoxel a, NavVoxel b, bool skipBricks = true) {
    return sparseLineWalk(v, a, b, skipBricks, sparse_any_detail::NoVisit{});
}
inline bool sparseLineOfSight(const SparseNavVolume& v, NavVoxel a, NavVoxel b, bool skipBricks = true) {
    return sparseLineWalk(v, a, b, skipBricks).clear;
}
// The same plain walk over any space given by solid(NavVoxel) (e.g. a dense VolumeGrid).
template <class Solid, class Visit = sparse_any_detail::NoVisit>
SparseLineResult voxelLineWalk(Solid&& solid, NavVoxel a, NavVoxel b, Visit&& visit = {}) {
    return sparse_any_detail::walk(solid, [](NavVoxel, NavVoxel&, NavVoxel&) { return false; }, a, b, visit);
}

// Off-mesh links on a sparse volume: GridLinks over endpoint indices, endpoints[i] is the voxel of node i.
// Endpoints must be distinct voxels inside the bounds (std::invalid_argument otherwise, like GridLinks).
struct SparseVolumeLinks {
    std::vector<NavVoxel> endpoints;
    GridLinks links;
    std::vector<std::pair<uint64_t, uint32_t>> byKey;   // (voxel key, endpoint) sorted by key
    bool empty() const { return links.empty(); }
    int64_t endpointOf(uint64_t key) const {
        auto it = std::lower_bound(byKey.begin(), byKey.end(), std::pair<uint64_t, uint32_t>{key, 0});
        return (it != byKey.end() && it->first == key) ? int64_t(it->second) : -1;
    }
};
inline SparseVolumeLinks makeSparseVolumeLinks(const SparseNavVolume& v, std::vector<NavVoxel> endpoints, std::vector<GridLink> links) {
    if (!sparseAnyAngleBoundsOk(v)) throw std::invalid_argument("NAV: sparse volume bounds too large for links");
    SparseVolumeLinks out;
    for (uint32_t i = 0; i < endpoints.size(); ++i) {
        if (!v.inside(endpoints[i])) throw std::invalid_argument("NAV: link endpoint outside the volume");
        out.byKey.push_back({sparseVoxelKey(v, endpoints[i]), i});
    }
    std::sort(out.byKey.begin(), out.byKey.end());
    for (std::size_t i = 1; i < out.byKey.size(); ++i)
        if (out.byKey[i].first == out.byKey[i - 1].first) throw std::invalid_argument("NAV: duplicate link endpoint");
    out.links = GridLinks(uint32_t(endpoints.size()), std::move(links));
    out.endpoints = std::move(endpoints);
    return out;
}

// h(v): euclid to the goal, or the LinkHeuristic bound (target mode) over euclid with links. Node ids for the
// shared LinkHeuristic: endpoints 0..K-1, K = the goal, K + 1 = the queried voxel.
class SparseAnyHeuristic {
    const SparseVolumeLinks* L_ = nullptr;
    NavVoxel goal_{}, q_{};
    LinkHeuristic lh_;
    NavVoxel at(uint32_t id) const {
        const uint32_t K = uint32_t(L_->endpoints.size());
        return id < K ? L_->endpoints[id] : id == K ? goal_ : q_;
    }
public:
    SparseAnyHeuristic(const SparseVolumeLinks* links, NavVoxel goal) : L_(links && !links->empty() ? links : nullptr), goal_(goal) {
        if (L_) lh_.target(&L_->links, uint32_t(L_->endpoints.size()), [&](uint32_t a, uint32_t b) { return sparseEuclid(at(a), at(b)); });
    }
    uint32_t operator()(NavVoxel v) {
        if (!L_) return sparseEuclid(v, goal_);
        q_ = v;
        return lh_(uint32_t(L_->endpoints.size()) + 1, [&](uint32_t a, uint32_t b) { return sparseEuclid(at(a), at(b)); });
    }
    const std::vector<uint32_t>& weights() const { return lh_.weights(); }
};

enum class SparseAnyAngleMode : uint8_t { ThetaStar = 0, LazyThetaStar = 1 };
struct SparseAnyAngleOptions {
    SparseAnyAngleMode mode = SparseAnyAngleMode::ThetaStar;
    uint32_t maxExpanded = kSparseAnyDefaultBudget;
    const SparseVolumeLinks* links = nullptr;
    bool skipBricks = true;   // false: plain line walks (same results, for tests and benchmarks)
};
struct SparseAnyPath {
    std::vector<NavVoxel> vertices;   // start .. end; consecutive vertices see each other (directed) or are a link edge
    std::vector<uint32_t> viaLink;    // with links: per vertex, link index + 1 when reached over a link (else empty)
    uint32_t cost = kSparseAnyInfinity;   // sum of euclid over the segments + link costs
    uint32_t expanded = 0;
    uint32_t lineTests = 0;           // line-of-sight walks run by the search
    bool reached = false;             // the path ends at the goal
    bool partial = false;             // budget hit or goal unreachable: the path ends at the nearest expanded voxel
    bool found() const { return reached; }
};
inline uint32_t sparseAnyPathCost(const std::vector<NavVoxel>& v, const std::vector<uint32_t>& viaLink = {}, const SparseVolumeLinks* links = nullptr) {
    uint32_t s = 0;
    for (std::size_t i = 1; i < v.size(); ++i)
        s = sparseSatAdd(s, (links && i < viaLink.size() && viaLink[i]) ? links->links.link(viaLink[i] - 1).cost : sparseEuclid(v[i - 1], v[i]));
    return s;
}
inline std::vector<Vec3> sparsePathPoints(const SparseNavVolume& v, const std::vector<NavVoxel>& vertices) {
    std::vector<Vec3> out;
    out.reserve(vertices.size());
    for (const auto& p : vertices) out.push_back(v.center(p));
    return out;
}

// Theta* / Lazy Theta* from voxel start to voxel goal (see the header comment). Throws std::invalid_argument when a
// bounds side exceeds kSparseAnyAngleMaxSide; a solid or outside start / goal gives an empty, not found path.
inline SparseAnyPath sparseAnyAngleSearch(const SparseNavVolume& vol, NavVoxel start, NavVoxel goal, const SparseAnyAngleOptions& opt = {}) {
    if (!sparseAnyAngleBoundsOk(vol)) throw std::invalid_argument("NAV: sparse any-angle volume too large");
    SparseAnyPath out;
    if (vol.solid(start) || vol.solid(goal)) return out;
    const SparseVolumeLinks* L = opt.links && !opt.links->empty() ? opt.links : nullptr;
    const bool lazy = opt.mode == SparseAnyAngleMode::LazyThetaStar;
    struct Node { uint32_t g = kSparseAnyInfinity; uint64_t parent = 0; uint32_t plink = 0; bool closed = false; };   // plink: edge + 1
    std::unordered_map<uint64_t, Node> nodes;
    SparseAnyHeuristic H(L, goal);
    auto los = [&](NavVoxel a, NavVoxel b) { ++out.lineTests; return sparseLineWalk(vol, a, b, opt.skipBricks).clear; };
    auto solid = [&](NavVoxel p) { return vol.solid(p); };
    const uint64_t sk = sparseVoxelKey(vol, start), gk = sparseVoxelKey(vol, goal);
    using QE = std::tuple<uint32_t, uint32_t, uint64_t>;   // f, h, key
    SearchFrontier<QE> open;
    {
        Node& s = nodes[sk];
        s.g = 0; s.parent = sk;
    }
    const uint32_t hs = H(start);
    open.push({hs, hs, sk});
    uint64_t nearest = sk;
    uint32_t nearestH = hs;
    auto relax = [&](uint64_t vk, NavVoxel vv, uint32_t nd, uint64_t np, uint32_t pl, auto& q) {
        Node& n = nodes[vk];
        if (nd < n.g) {
            n.g = nd; n.parent = np; n.plink = pl;
            const uint32_t h = H(vv);
            q.push({sparseSatAdd(nd, h), h, vk});
        }
    };
    auto closedAt = [&](uint64_t k) { auto it = nodes.find(k); return it != nodes.end() && it->second.closed; };
    runBestFirstSearch(open,
        [&](const QE& e) {
            const uint64_t uk = std::get<2>(e);
            Node& U = nodes.at(uk);
            if (U.closed || std::get<0>(e) != sparseSatAdd(U.g, std::get<1>(e))) return SearchStep::Skip;
            const NavVoxel u = sparseVoxelOfKey(vol, uk);
            if (lazy && uk != sk && !U.plink && !los(sparseVoxelOfKey(vol, U.parent), u)) {
                // SetVertex: best closed predecessor over the 26 steps, then the enabled link edges entering u
                uint32_t best = kSparseAnyInfinity, bl = 0;
                uint64_t bp = U.parent;
                for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy && !dz) continue;
                    const NavVoxel w{u[0] + dx, u[1] + dy, u[2] + dz};
                    if (!vol.inside(w)) continue;
                    const uint64_t wk = sparseVoxelKey(vol, w);
                    auto it = nodes.find(wk);
                    if (it == nodes.end() || !it->second.closed || !sparseStepLegal(solid, w, -dx, -dy, -dz)) continue;
                    const uint32_t c = sparseSatAdd(it->second.g, sparseEuclid(w, u));
                    if (c < best) { best = c; bp = wk; bl = 0; }
                }
                if (L) {
                    const int64_t id = L->endpointOf(uk);
                    if (id >= 0) L->links.forIn(uint32_t(id), [&](uint32_t ed) {
                        const auto& x = L->links.edge(ed);
                        if (!L->links.enabled(ed)) return;
                        const uint64_t wk = sparseVoxelKey(vol, L->endpoints[x.from]);
                        auto it = nodes.find(wk);
                        if (it == nodes.end() || !it->second.closed) return;
                        const uint32_t c = sparseSatAdd(it->second.g, x.cost);
                        if (c < best) { best = c; bp = wk; bl = ed + 1; }
                    });
                }
                U.g = best; U.parent = bp; U.plink = bl;
            }
            U.closed = true;
            if (uk == gk) { out.reached = true; return SearchStep::Stop; }
            if (out.expanded >= opt.maxExpanded) return SearchStep::Stop;
            ++out.expanded;
            return SearchStep::Expand;
        },
        [&](const QE& e, auto& q) {
            const uint64_t uk = std::get<2>(e);
            const Node U = nodes.at(uk);
            const NavVoxel u = sparseVoxelOfKey(vol, uk), pv = sparseVoxelOfKey(vol, U.parent);
            const uint32_t gp = nodes.at(U.parent).g;
            const uint32_t hc = std::get<1>(e);   // h(u) of the live entry
            if (hc < nearestH || (hc == nearestH && uk < nearest)) { nearest = uk; nearestH = hc; }
            for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy && !dz) continue;
                if (!sparseStepLegal(solid, u, dx, dy, dz)) continue;
                const NavVoxel v{u[0] + dx, u[1] + dy, u[2] + dz};
                const uint64_t vk = sparseVoxelKey(vol, v);
                if (closedAt(vk)) continue;
                uint32_t nd;
                uint64_t np;
                if (!U.plink && (lazy || los(pv, v))) { nd = sparseSatAdd(gp, sparseEuclid(pv, v)); np = U.parent; }
                else { nd = sparseSatAdd(U.g, sparseEuclid(u, v)); np = uk; }
                relax(vk, v, nd, np, 0, q);
            }
            if (L) {
                const int64_t id = L->endpointOf(uk);
                if (id >= 0) L->links.forOut(uint32_t(id), [&](uint32_t ed) {
                    const auto& x = L->links.edge(ed);
                    const NavVoxel t = L->endpoints[x.to];
                    if (!L->links.enabled(ed) || vol.solid(t)) return;
                    const uint64_t tk = sparseVoxelKey(vol, t);
                    if (closedAt(tk)) return;
                    relax(tk, t, sparseSatAdd(U.g, x.cost), uk, ed + 1, q);
                });
            }
        });
    const uint64_t end = out.reached ? gk : nearest;
    out.partial = !out.reached;
    out.cost = nodes.at(end).g;
    for (uint64_t k = end;;) {
        const Node& n = nodes.at(k);
        out.vertices.push_back(sparseVoxelOfKey(vol, k));
        if (L) out.viaLink.push_back(n.plink ? L->links.edge(n.plink - 1).link + 1 : 0u);
        if (k == sk) break;
        k = n.parent;
    }
    std::reverse(out.vertices.begin(), out.vertices.end());
    std::reverse(out.viaLink.begin(), out.viaLink.end());
    return out;
}
inline SparseAnyPath sparseThetaStar(const SparseNavVolume& vol, NavVoxel start, NavVoxel goal, uint32_t maxExpanded = kSparseAnyDefaultBudget,
                                     const SparseVolumeLinks* links = nullptr) {
    return sparseAnyAngleSearch(vol, start, goal, {SparseAnyAngleMode::ThetaStar, maxExpanded, links, true});
}
inline SparseAnyPath sparseLazyThetaStar(const SparseNavVolume& vol, NavVoxel start, NavVoxel goal, uint32_t maxExpanded = kSparseAnyDefaultBudget,
                                         const SparseVolumeLinks* links = nullptr) {
    return sparseAnyAngleSearch(vol, start, goal, {SparseAnyAngleMode::LazyThetaStar, maxExpanded, links, true});
}

// String pulling (post-smoothing) of any voxel path with the sparse line test and the shared greedy window
// (stringPullIndices). viaLink (optional, per vertex, non-zero = entered over a link) keeps every link step: a
// segment never spans a vertex entered over a link, so both ends of a link stay. outViaLink receives the flags of
// the kept vertices.
inline std::vector<NavVoxel> sparseStringPull(const SparseNavVolume& vol, const std::vector<NavVoxel>& path, const std::vector<uint32_t>& viaLink = {},
                                              std::size_t window = ~std::size_t(0), std::vector<uint32_t>* outViaLink = nullptr) {
    std::vector<NavVoxel> out;
    if (outViaLink) outViaLink->clear();
    if (path.empty()) return out;
    auto via = [&](std::size_t m) { return m < viaLink.size() ? viaLink[m] : 0u; };
    out.push_back(path[0]);
    if (outViaLink) outViaLink->push_back(via(0));
    for (std::size_t j : stringPullIndices(path.size(), window, [&](std::size_t i, std::size_t j) {
             for (std::size_t m = i + 1; m <= j; ++m) if (via(m)) return false;
             return sparseLineOfSight(vol, path[i], path[j]);
         })) {
        out.push_back(path[j]);
        if (outViaLink) outViaLink->push_back(via(j));
    }
    return out;
}

} // namespace aiverse::nav
