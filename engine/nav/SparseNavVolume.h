// Sparse navigation volume (NAV stage 3 foundation): the one walkability source every sparse 3D search reads
// (hierarchical volume search, 3D flow fields, volume Theta*). Built from SPATIUM sparse volumes without copying
// them densely: the space is cut into 8x8x8 bricks (the SparseBrickVolume brick size), each brick is all free,
// all solid or mixed with a 512-bit solid mask. Bricks absent from the index read as the background (free for open
// air, solid for rock around caves). Voxels outside the half-open bounds [lo, hi) are solid.
//
// Coordinates: voxel v covers [origin + v * cell, origin + (v + 1) * cell). Brick key = floor(v / 8), local index
// lx + 8 * (ly + 8 * lz) - the same convention as spatial::SparseBrickVolume. Bricks are stored sorted by key in
// lexicographic (x, y, z) order, so the layout does not depend on insertion history.
// GPU layout (gpuWords): see the comment on gpuWords below; twins read it with the same binary search.
// Builders: sparseNavFromBricks (SPATIUM SparseBrickVolume), sparseNavFromOctree (SPATIUM SparseVoxelOctree, only
// occupied subtrees visited), sparseNavFromGrid (dense VolumeGrid, for cross checks).
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/spatial/SparseBrickVolume.h"
#include "engine/spatial/SparseVoxelOctree.h"
#include "VolumeNavigation.h"

namespace aiverse::nav {

using NavVoxel = std::array<int32_t, 3>;
inline constexpr int32_t kNavBrickLog2 = 3;
inline constexpr int32_t kNavBrick = 1 << kNavBrickLog2;   // 8
inline constexpr uint32_t kNavBrickVoxels = 512;
inline constexpr uint32_t kNavBrickMaskWords = 16;          // 512 bits as uint32
enum class NavBrickState : uint8_t { Free = 0, Solid = 1, Mixed = 2 };

inline NavVoxel navBrickOf(NavVoxel v) { return {v[0] >> kNavBrickLog2, v[1] >> kNavBrickLog2, v[2] >> kNavBrickLog2}; }
inline uint32_t navLocalIndex(NavVoxel v) {
    return uint32_t(v[0] & (kNavBrick - 1)) + 8u * (uint32_t(v[1] & (kNavBrick - 1)) + 8u * uint32_t(v[2] & (kNavBrick - 1)));
}
inline NavVoxel navVoxelOf(NavVoxel brick, uint32_t local) {
    return {brick[0] * kNavBrick + int32_t(local & 7u), brick[1] * kNavBrick + int32_t((local >> 3) & 7u), brick[2] * kNavBrick + int32_t(local >> 6)};
}

struct SparseNavVolume {
    Vec3 origin{};
    Fixed cell = Fixed::fromInt(1);
    NavVoxel lo{0, 0, 0}, hi{0, 0, 0};       // half-open voxel bounds; outside is solid
    bool backgroundSolid = false;            // state of voxels in bricks absent from the index
    std::vector<NavVoxel> keys;              // sorted brick keys
    std::vector<NavBrickState> states;       // per brick
    std::vector<uint32_t> maskOffset;        // per brick: word offset into masks (Mixed only, else ~0u)
    std::vector<uint32_t> masks;             // kNavBrickMaskWords words per mixed brick, bit set = solid

    bool inside(NavVoxel v) const {
        return v[0] >= lo[0] && v[1] >= lo[1] && v[2] >= lo[2] && v[0] < hi[0] && v[1] < hi[1] && v[2] < hi[2];
    }
    // Index of the brick with this key, or -1.
    int64_t findBrick(NavVoxel key) const {
        auto it = std::lower_bound(keys.begin(), keys.end(), key);
        return (it != keys.end() && *it == key) ? int64_t(it - keys.begin()) : -1;
    }
    NavBrickState brickState(NavVoxel key) const {
        const int64_t b = findBrick(key);
        return b < 0 ? (backgroundSolid ? NavBrickState::Solid : NavBrickState::Free) : states[std::size_t(b)];
    }
    bool solid(NavVoxel v) const {
        if (!inside(v)) return true;
        const int64_t b = findBrick(navBrickOf(v));
        if (b < 0) return backgroundSolid;
        const auto s = states[std::size_t(b)];
        if (s != NavBrickState::Mixed) return s == NavBrickState::Solid;
        const uint32_t l = navLocalIndex(v);
        return (masks[maskOffset[std::size_t(b)] + (l >> 5)] >> (l & 31u)) & 1u;
    }
    bool solid(int32_t x, int32_t y, int32_t z) const { return solid(NavVoxel{x, y, z}); }

    std::optional<NavVoxel> voxelOf(Vec3 p) const {
        auto r = (p - origin) / cell;
        NavVoxel v{int32_t(r.x.floorInt()), int32_t(r.y.floorInt()), int32_t(r.z.floorInt())};
        if (!inside(v)) return std::nullopt;
        return v;
    }
    Vec3 center(NavVoxel v) const {
        return origin + Vec3{cell * v[0], cell * v[1], cell * v[2]} + Vec3{cell / 2, cell / 2, cell / 2};
    }

    // GPU buffer (uint words), read by every sparse 3D twin:
    //   [0..2] lo, [3..5] hi (int32 as uint), [6] backgroundSolid, [7] brick count B,
    //   [8 .. 8+3B) keys (x, y, z), then B words state | (maskOffset << 2) (maskOffset relative to the mask section,
    //   0 for non-mixed), then the mask section (16 words per mixed brick).
    std::vector<uint32_t> gpuWords() const {
        std::vector<uint32_t> w;
        const uint32_t B = uint32_t(keys.size());
        w.reserve(8 + 4 * std::size_t(B) + masks.size());
        for (int a = 0; a < 3; ++a) w.push_back(uint32_t(lo[std::size_t(a)]));
        for (int a = 0; a < 3; ++a) w.push_back(uint32_t(hi[std::size_t(a)]));
        w.push_back(backgroundSolid ? 1u : 0u);
        w.push_back(B);
        for (const auto& k : keys) for (int a = 0; a < 3; ++a) w.push_back(uint32_t(k[std::size_t(a)]));
        for (uint32_t b = 0; b < B; ++b)
            w.push_back(uint32_t(states[b]) | ((states[b] == NavBrickState::Mixed ? maskOffset[b] : 0u) << 2));
        w.insert(w.end(), masks.begin(), masks.end());
        return w;
    }
};

namespace sparse_nav_detail {
// Classify a 512-bit solid mask and append the brick (bricks must be appended in sorted key order).
inline void appendBrick(SparseNavVolume& v, NavVoxel key, const std::array<uint32_t, kNavBrickMaskWords>& m) {
    uint32_t ones = 0;
    for (uint32_t w : m) ones += uint32_t(std::popcount(w));
    const NavBrickState s = ones == 0 ? NavBrickState::Free : ones == kNavBrickVoxels ? NavBrickState::Solid : NavBrickState::Mixed;
    if (s == (v.backgroundSolid ? NavBrickState::Solid : NavBrickState::Free)) return;   // equals background: omit
    v.keys.push_back(key);
    v.states.push_back(s);
    if (s == NavBrickState::Mixed) {
        v.maskOffset.push_back(uint32_t(v.masks.size()));
        v.masks.insert(v.masks.end(), m.begin(), m.end());
    } else {
        v.maskOffset.push_back(~0u);
    }
}
inline bool validBounds(NavVoxel lo, NavVoxel hi) {
    for (int a = 0; a < 3; ++a) if (hi[std::size_t(a)] <= lo[std::size_t(a)]) return false;
    return true;
}
} // namespace sparse_nav_detail

// From a SPATIUM sparse brick volume: `solidOf(value)` says whether an ACTIVE voxel blocks; inactive voxels and
// absent bricks read as `backgroundSolid`. Only the bricks the source holds are visited (plus nothing else), so the
// cost is proportional to the stored bricks, not to the bounds.
template <class T, class SolidOf>
std::optional<SparseNavVolume> sparseNavFromBricks(const spatial::SparseBrickVolume<T>& src, SolidOf&& solidOf,
                                                   bool backgroundSolid, NavVoxel lo, NavVoxel hi,
                                                   Vec3 origin = {}, Fixed cell = Fixed::fromInt(1)) {
    static_assert(spatial::SparseBrickVolume<T>::kBrickLog2 == kNavBrickLog2, "brick size must match");
    if (!sparse_nav_detail::validBounds(lo, hi) || cell <= Fixed{}) return std::nullopt;
    SparseNavVolume v;
    v.origin = origin; v.cell = cell; v.lo = lo; v.hi = hi; v.backgroundSolid = backgroundSolid;
    src.forEachBrick([&](const spatial::VoxelCoord& key, const auto& brick) {   // lexicographic key order
        std::array<uint32_t, kNavBrickMaskWords> m{};
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
            const bool s = brick.active(int(l)) ? bool(solidOf(brick.values[l])) : backgroundSolid;
            if (s) m[l >> 5] |= 1u << (l & 31u);
        }
        sparse_nav_detail::appendBrick(v, NavVoxel{key[0], key[1], key[2]}, m);
    });
    return v;
}

// From a SPATIUM sparse voxel octree over [0, side)^3 (side = 2^levels; these are the bounds): `solidOf(value)` says
// whether an OCCUPIED voxel blocks; unoccupied voxels read as `backgroundSolid` (open air: false; rock around carved
// cells: true, with carved cells stored as occupied non-solid values). Only occupied subtrees are visited through the
// octree's public layout (nodes(), values(), childRank), so the cost is proportional to the stored voxels, not side^3.
// Bricks are the octree subtrees of side 8 (the whole cube when side < 8). nullopt for an empty-layout octree.
template <class SolidOf>
std::optional<SparseNavVolume> sparseNavFromOctree(const spatial::SparseVoxelOctree& svo, SolidOf&& solidOf, bool backgroundSolid,
                                                   Vec3 origin = {}, Fixed cell = Fixed::fromInt(1)) {
    const uint32_t L = svo.levels();
    if (!L || svo.nodes().empty() || cell <= Fixed{}) return std::nullopt;
    const int32_t side = int32_t(svo.side());
    SparseNavVolume v;
    v.origin = origin; v.cell = cell; v.lo = {0, 0, 0}; v.hi = {side, side, side}; v.backgroundSolid = backgroundSolid;
    std::vector<std::pair<NavVoxel, std::array<uint32_t, kNavBrickMaskWords>>> bricks;
    std::array<uint32_t, kNavBrickMaskWords> fill{};
    if (backgroundSolid) fill.fill(0xffffffffu);
    const auto& nodes = svo.nodes();
    const auto& values = svo.values();
    // explicit stack of (node, level, corner, brick slot); the root covers the whole cube
    struct Item { uint32_t node, level; int32_t x, y, z; int64_t slot; };
    std::vector<Item> stack{{0u, 0u, 0, 0, 0, -1}};
    while (!stack.empty()) {
        Item it = stack.back();
        stack.pop_back();
        const int32_t size = side >> it.level;   // side of this node's cube
        if (it.slot < 0 && size <= kNavBrick) {
            it.slot = int64_t(bricks.size());
            bricks.push_back({{it.x >> kNavBrickLog2, it.y >> kNavBrickLog2, it.z >> kNavBrickLog2}, fill});
        }
        const uint32_t w = nodes[it.node], mask = w & 0xffu, first = w >> 8;
        const int32_t half = size >> 1;
        for (uint32_t c = 0; c < 8; ++c) {
            if (!(mask & (1u << c))) continue;
            const uint32_t idx = first + spatial::SparseVoxelOctree::childRank(mask, c);
            const int32_t cx = it.x + int32_t(c & 1u) * half, cy = it.y + int32_t((c >> 1) & 1u) * half, cz = it.z + int32_t((c >> 2) & 1u) * half;
            if (it.level + 1 == L) {
                auto& m = bricks[size_t(it.slot)].second;
                const uint32_t l = navLocalIndex({cx, cy, cz});
                if (solidOf(values[idx])) m[l >> 5] |= 1u << (l & 31u);
                else m[l >> 5] &= ~(1u << (l & 31u));
            } else {
                stack.push_back({idx, it.level + 1, cx, cy, cz, it.slot});
            }
        }
    }
    std::sort(bricks.begin(), bricks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [key, m] : bricks) sparse_nav_detail::appendBrick(v, key, m);
    return v;
}

// From a dense VolumeGrid (VolumeNavigation.h), keeping its origin and cell size; background free. Used to check the
// sparse searches against the dense ones on the same space.
inline SparseNavVolume sparseNavFromGrid(const VolumeGrid& g) {
    SparseNavVolume v;
    v.origin = g.origin; v.cell = g.cell; v.lo = {0, 0, 0}; v.hi = {g.nx, g.ny, g.nz}; v.backgroundSolid = false;
    const int32_t bx = (g.nx + kNavBrick - 1) / kNavBrick, by = (g.ny + kNavBrick - 1) / kNavBrick, bz = (g.nz + kNavBrick - 1) / kNavBrick;
    for (int32_t x = 0; x < bx; ++x) for (int32_t y = 0; y < by; ++y) for (int32_t z = 0; z < bz; ++z) {
        std::array<uint32_t, kNavBrickMaskWords> m{};
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
            const NavVoxel p = navVoxelOf({x, y, z}, l);
            if (g.inside(p[0], p[1], p[2]) && g.blocked[g.index(p[0], p[1], p[2])]) m[l >> 5] |= 1u << (l & 31u);
        }
        sparse_nav_detail::appendBrick(v, {x, y, z}, m);
    }
    return v;
}

} // namespace aiverse::nav
