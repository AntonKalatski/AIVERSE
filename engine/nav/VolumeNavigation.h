// Volume navigation (NAV): paths through free 3D space on a bounded occupancy grid built from boxes inflated by the
// agent radius. A* over 26 neighbours with integer costs (10 face / 14 edge / 17 corner, no corner cutting), an
// octile-3D heuristic, a quarter-cell line-of-sight walk for smoothing, and a partial path toward the nearest expanded
// cell when the expansion budget runs out. Moved from the bots library (VolumeNav.h), bit-identical (golden
// nav_path_migration "volume"); the bots names stay available there.
// Off-mesh links (GridLinks over cell indices x + nx * (y + ny * z)): enabled link edges after the 26 steps, with the
// LinkHeuristic bound over the octile-3D metric. Without links the search is the moved code unchanged.
// GPU twin: GpuVolumeNavigation.h (searches and line tests, one thread per query).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <vector>
#include "engine/core/Fixed.h"
#include "BestFirstSearch.h"
#include "GridLinks.h"

namespace aiverse::nav {

struct VolumeGrid {
    Vec3 origin{};
    Fixed cell = Fixed::fromInt(2);
    int32_t nx = 0, ny = 0, nz = 0;
    std::vector<uint8_t> blocked;   // index = x + nx*(y + ny*z)
    std::size_t index(int32_t x, int32_t y, int32_t z) const { return std::size_t(x) + std::size_t(nx) * (std::size_t(y) + std::size_t(ny) * std::size_t(z)); }
    bool inside(int32_t x, int32_t y, int32_t z) const { return x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz; }
    bool solid(int32_t x, int32_t y, int32_t z) const { return !inside(x, y, z) || blocked[index(x, y, z)]; }
};
struct VolumeCell { int32_t x = 0, y = 0, z = 0; auto operator<=>(const VolumeCell&) const = default; };
inline constexpr std::size_t kVolumeMaxCells = 1u << 22;

inline std::optional<VolumeCell> volumeCellOf(const VolumeGrid& g, Vec3 p) {
    auto r = (p - g.origin) / g.cell;
    VolumeCell c{int32_t(r.x.floorInt()), int32_t(r.y.floorInt()), int32_t(r.z.floorInt())};
    if (!g.inside(c.x, c.y, c.z)) return std::nullopt;
    return c;
}
inline Vec3 volumeCenter(const VolumeGrid& g, VolumeCell c) {
    return g.origin + Vec3{g.cell * c.x, g.cell * c.y, g.cell * c.z} + Vec3{g.cell / 2, g.cell / 2, g.cell / 2};
}
inline VolumeCell volumeCellAt(const VolumeGrid& g, std::size_t i) {
    VolumeCell c;
    c.x = int32_t(i % std::size_t(g.nx)); c.y = int32_t((i / std::size_t(g.nx)) % std::size_t(g.ny)); c.z = int32_t(i / (std::size_t(g.nx) * g.ny));
    return c;
}

// Build over the box [areaMin, areaMax] from obstacle boxes (anything with Vec3 min, max) inflated by `radius`.
// Returns nullopt for invalid sizes.
template <class Box>
std::optional<VolumeGrid> buildVolumeGrid(Vec3 areaMin, Vec3 areaMax, Fixed cell, Fixed radius, std::span<const Box> obstacles) {
    if (cell <= Fixed{} || radius < Fixed{}) return std::nullopt;
    VolumeGrid g;
    g.origin = areaMin; g.cell = cell;
    auto size = areaMax - areaMin;
    g.nx = int32_t((size.x / cell).toInt()); g.ny = int32_t((size.y / cell).toInt()); g.nz = int32_t((size.z / cell).toInt());
    if (g.nx < 1 || g.ny < 1 || g.nz < 1 || std::size_t(g.nx) * std::size_t(g.ny) * std::size_t(g.nz) > kVolumeMaxCells) return std::nullopt;
    g.blocked.assign(std::size_t(g.nx) * g.ny * g.nz, 0);
    for (const auto& b : obstacles) {
        Vec3 lo = b.min - Vec3{radius, radius, radius}, hi = b.max + Vec3{radius, radius, radius};
        auto c0 = (lo - g.origin) / cell, c1 = (hi - g.origin) / cell;
        int32_t x0 = std::max<int32_t>(0, int32_t(c0.x.floorInt())), y0 = std::max<int32_t>(0, int32_t(c0.y.floorInt())), z0 = std::max<int32_t>(0, int32_t(c0.z.floorInt()));
        int32_t x1 = std::min<int32_t>(g.nx - 1, int32_t(c1.x.floorInt())), y1 = std::min<int32_t>(g.ny - 1, int32_t(c1.y.floorInt())), z1 = std::min<int32_t>(g.nz - 1, int32_t(c1.z.floorInt()));
        for (int32_t z = z0; z <= z1; ++z) for (int32_t y = y0; y <= y1; ++y) for (int32_t x = x0; x <= x1; ++x) g.blocked[g.index(x, y, z)] = 1;
    }
    return g;
}

// Straight segment through free cells only (supercover walk sampled at quarter cells).
inline bool volumeLineClear(const VolumeGrid& g, Vec3 a, Vec3 b) {
    auto d = b - a;
    auto len = d.length();
    int64_t steps = std::max<int64_t>(1, (len / (g.cell / 4)).toInt() + 1);
    for (int64_t i = 0; i <= steps; ++i) {
        auto p = a + d * Fixed::fromRatio(i, steps);
        auto c = volumeCellOf(g, p);
        if (!c || g.solid(c->x, c->y, c->z)) return false;
    }
    return true;
}

// Octile distance in 3D between two cells (10 / 14 / 17).
inline int64_t volumeOctile(VolumeCell a, VolumeCell b) {
    int64_t dx = std::abs(a.x - b.x), dy = std::abs(a.y - b.y), dz = std::abs(a.z - b.z);
    int64_t m = std::max({dx, dy, dz}), cc = std::min({dx, dy, dz}), md = dx + dy + dz - m - cc;
    return 17 * cc + 14 * (md - cc) + 10 * (m - md);
}

struct VolumePath { std::vector<Vec3> points; uint32_t expanded = 0; bool partial = false; std::vector<uint32_t> cells; std::vector<uint32_t> viaLink; };

// A* from start to goal (cell centres, then the exact goal). maxExpanded bounds the work; when exhausted the path to the
// expanded cell nearest to the goal is returned with partial=true. `cells` holds the raw cell path (before smoothing),
// `viaLink` per cell the link (index + 1) used to enter it (empty without links).
inline std::optional<VolumePath> findVolumePath(const VolumeGrid& g, Vec3 start, Vec3 goal, uint32_t maxExpanded = 200000, bool smooth = true,
                                                const GridLinks* links = nullptr) {
    auto s = volumeCellOf(g, start), t = volumeCellOf(g, goal);
    if (!s || !t || g.solid(s->x, s->y, s->z) || g.solid(t->x, t->y, t->z)) return std::nullopt;
    if (links && links->empty()) links = nullptr;
    auto ti0 = g.index(t->x, t->y, t->z);
    LinkHeuristic lh;
    auto base = [&](uint32_t a, uint32_t b) { return uint32_t(volumeOctile(volumeCellAt(g, a), volumeCellAt(g, b))); };
    if (links) lh.target(links, uint32_t(ti0), base);
    auto h = [&](VolumeCell c) -> int64_t {
        if (links) return int64_t(lh(uint32_t(g.index(c.x, c.y, c.z)), base));
        return volumeOctile(c, *t);
    };
    using Node = std::tuple<int64_t, int64_t, std::size_t>;   // f, g, index (deterministic tie-break by index)
    SearchFrontier<Node> open;
    std::map<std::size_t, int64_t> best;
    std::map<std::size_t, std::size_t> parent;
    std::map<std::size_t, uint32_t> plink;
    auto si = g.index(s->x, s->y, s->z), ti = ti0;
    best[si] = 0;
    open.push({h(*s), 0, si});
    VolumePath out;
    std::size_t nearest = si;
    int64_t nearestH = h(*s);
    bool found = false;
    runBestFirstSearch(open,
        [&](const Node& n) {
            const auto& [f, gc, i] = n;
            if (best[i] != gc) return SearchStep::Skip;
            if (i == ti) { found = true; return SearchStep::Stop; }
            return ++out.expanded > maxExpanded ? SearchStep::Stop : SearchStep::Expand;
        },
        [&](const Node& n, auto& frontier) {
            const auto [f, gc, i] = n;
            auto c = volumeCellAt(g, i);
            auto hc = h(c);
            if (hc < nearestH || (hc == nearestH && i < nearest)) { nearest = i; nearestH = hc; }
            for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy && !dz) continue;
                VolumeCell nb{c.x + dx, c.y + dy, c.z + dz};
                if (g.solid(nb.x, nb.y, nb.z)) continue;
                int axes = (dx != 0) + (dy != 0) + (dz != 0);
                if (axes > 1 && ((dx && g.solid(c.x + dx, c.y, c.z)) || (dy && g.solid(c.x, c.y + dy, c.z)) || (dz && g.solid(c.x, c.y, c.z + dz)))) continue;   // no corner cutting
                int64_t cost = gc + (axes == 1 ? 10 : axes == 2 ? 14 : 17);
                auto ni = g.index(nb.x, nb.y, nb.z);
                auto it = best.find(ni);
                if (it == best.end() || cost < it->second) { best[ni] = cost; parent[ni] = i; if (links) plink[ni] = 0; frontier.push({cost + h(nb), cost, ni}); }
            }
            if (links) links->forOut(uint32_t(i), [&](uint32_t e) {
                const auto& x = links->edge(e);
                if (!links->enabled(e) || x.to >= g.blocked.size() || g.blocked[x.to]) return;
                int64_t cost = gc + int64_t(x.cost);
                auto it = best.find(x.to);
                if (it == best.end() || cost < it->second) {
                    best[x.to] = cost; parent[x.to] = i; plink[x.to] = x.link + 1;
                    frontier.push({cost + h(volumeCellAt(g, x.to)), cost, std::size_t(x.to)});
                }
            });
        });
    auto end = found ? ti : nearest;
    out.partial = !found;
    std::vector<Vec3> raw;
    for (auto i = end;;) {
        raw.push_back(volumeCenter(g, volumeCellAt(g, i)));
        out.cells.push_back(uint32_t(i));
        if (links) { auto it = plink.find(i); out.viaLink.push_back(it == plink.end() ? 0u : it->second); }
        if (i == si) break;
        i = parent.at(i);
    }
    std::reverse(raw.begin(), raw.end());
    std::reverse(out.cells.begin(), out.cells.end());
    std::reverse(out.viaLink.begin(), out.viaLink.end());
    raw.front() = start;
    if (found) raw.back() = goal;
    if (smooth && raw.size() > 2) {
        // a link step is kept as a corner (both of its ends)
        std::vector<Vec3> sm{raw.front()};
        std::size_t k = 0;
        auto crossesLink = [&](std::size_t a, std::size_t b) {
            for (std::size_t m = a + 1; m <= b && m < out.viaLink.size(); ++m) if (out.viaLink[m]) return true;
            return false;
        };
        while (k + 1 < raw.size()) {
            std::size_t j = raw.size() - 1;
            while (j > k + 1 && (crossesLink(k, j) || !volumeLineClear(g, raw[k], raw[j]))) --j;
            sm.push_back(raw[j]);
            k = j;
        }
        raw = std::move(sm);
    }
    out.points = std::move(raw);
    return out;
}

} // namespace aiverse::nav
