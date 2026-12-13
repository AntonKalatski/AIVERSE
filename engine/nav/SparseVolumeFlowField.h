// 3D flow fields over a sparse navigation volume (NAV stage 3b): many agents moving to one goal area through large,
// mostly empty (or mostly solid) spaces read one shared field instead of searching one path each.
//
// Walkability: SparseNavVolume (8x8x8 bricks). Steps: the 26 neighbours of VolumeNavigation.h with the same integer
// costs (10 face / 14 edge / 17 corner) and the same no-corner-cutting rule, evaluated forward from the moving voxel
// (a step from c along (dx, dy, dz) needs c + (dx, 0, 0), c + (0, dy, 0), c + (0, 0, dz) free for the non-zero axes; the
// rule is not symmetric for corner steps, so the field always evaluates the step in the direction of travel).
//
// Integration field: value(v) = cost of the cheapest walk from v into any goal voxel (goals 0, unreached
// kSparseFlowInfinity). One reverse integer Dijkstra (integerDijkstra, BestFirstSearch.h) from all goal voxels.
// Storage is sparse per brick: only bricks holding at least one reached voxel are kept (512 values + 512 direction
// codes + a 16-word solid mask per brick), sorted by key; nothing is allocated for the bounds.
//
// Region (SparseFlowRegion): the space the field may use, so that a huge open volume is not flooded.
//   - corridor: a sorted list of allowed brick keys (e.g. sparseFlowCorridor over a coarse route, widened);
//   - brickRadius: allowed bricks within this Chebyshev brick distance of a goal brick;
//   - maxBricks: hard cap on stored bricks; a build that would store more fails with overflow() (never silently cut).
//   Voxels outside the region read as solid, for steps and for the corner rule alike (the region is a wall).
//   Without corridor and radius the field is limited only by the volume and maxBricks.
//
// Direction field: per voxel the code of the best move, as gridFlowDirectionsLinked does in 2D:
//   k in 0..25  the 26 steps in the fixed order dz, dy, dx (each -1, 0, 1, the centre skipped) = kSparseFlowSteps,
//   kSparseFlowLink + e  the enabled off-mesh link edge e (GridLinks edge index), out-list order,
//   kSparseFlowNone  goals, solid, unreached voxels.
//   The move minimising value(next) + cost wins; the first in that order wins ties (strict <). Following the codes
//   from any reached voxel reaches a goal with a total cost equal to the field value (values strictly decrease).
//
// Off-mesh links (GridLinks.h): link node ids index a voxel table (SparseFlowLinks::voxels, distinct voxels), so
// links work at any volume size; GridLinks is built over voxels.size() nodes. An enabled link edge from -> to between
// free voxels of the region offers value(from) = value(to) + cost. The GPU twin resolves the same table.
//
// Updates (update): after bricks of the volume change (and/or links were switched), the field is repaired only where
// the change can matter: voxels in changed bricks and every voxel whose descent chain enters a changed brick (or uses
// a step whose voxels touch one) are reset; untouched voxels next to them reseed a Dijkstra that also lowers values
// where a change opened a shorter way. Guarantee: values and directions after update(...) equal a fresh build on the
// new volume with the same goals, region and links (tested), provided every changed brick and every switched link is
// reported. Volume bounds, origin and cell must not change (update returns false; rebuild). The Dijkstra work is
// limited to the affected voxels; the taint scan is linear-logarithmic in the stored field.
//
// Determinism: integers only, fixed iteration orders; the GPU twin (GpuSparseVolumeFlowField.h) is bit-identical.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>
#include "engine/core/Fixed.h"
#include "BestFirstSearch.h"
#include "GridLinks.h"
#include "SparseNavVolume.h"

namespace aiverse::nav {

inline constexpr uint32_t kSparseFlowInfinity = 0xffffffffu;
inline constexpr uint32_t kSparseFlowLink = 26, kSparseFlowNone = 0xffffffffu;
inline constexpr uint32_t kSparseFlowMaxBricks = 1u << 22;   // global voxel index slot * 512 + local fits in 32 bits

struct SparseFlowStep { int8_t dx = 0, dy = 0, dz = 0; uint8_t cost = 0; };
inline constexpr std::array<SparseFlowStep, 26> kSparseFlowSteps = [] {
    std::array<SparseFlowStep, 26> s{};
    int k = 0;
    for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
        if (!dx && !dy && !dz) continue;
        const int axes = (dx != 0) + (dy != 0) + (dz != 0);
        s[std::size_t(k++)] = {int8_t(dx), int8_t(dy), int8_t(dz), uint8_t(axes == 1 ? 10 : axes == 2 ? 14 : 17)};
    }
    return s;
}();
// Bit of offset (x, y, z) in -1..1 in a 27-bit neighbourhood mask (13 = the centre).
inline constexpr uint32_t sparseFlowNbBit(int x, int y, int z) { return 1u << ((x + 1) + 3 * ((y + 1) + 3 * (z + 1))); }
// Per step k, the neighbourhood voxels that must be free: forward from the centre (target and corner voxels), and for
// the reverse view (the centre is the target: the source -d and the corners of the step from it).
struct SparseFlowStepMasks { std::array<uint32_t, 26> forward{}, reverse{}; };
inline constexpr SparseFlowStepMasks kSparseFlowStepMasks = [] {
    SparseFlowStepMasks m{};
    for (int k = 0; k < 26; ++k) {
        const auto& s = kSparseFlowSteps[std::size_t(k)];
        const int axes = (s.dx != 0) + (s.dy != 0) + (s.dz != 0);
        uint32_t f = sparseFlowNbBit(s.dx, s.dy, s.dz), r = sparseFlowNbBit(-s.dx, -s.dy, -s.dz);
        if (axes > 1) {
            if (s.dx) { f |= sparseFlowNbBit(s.dx, 0, 0); r |= sparseFlowNbBit(0, -s.dy, -s.dz); }
            if (s.dy) { f |= sparseFlowNbBit(0, s.dy, 0); r |= sparseFlowNbBit(-s.dx, 0, -s.dz); }
            if (s.dz) { f |= sparseFlowNbBit(0, 0, s.dz); r |= sparseFlowNbBit(-s.dx, -s.dy, 0); }
        }
        m.forward[std::size_t(k)] = f; m.reverse[std::size_t(k)] = r;
    }
    return m;
}();
// Neighbour-brick table index of brick offset (bx, by, bz) in -1..1 (13 = the brick itself).
inline constexpr uint32_t sparseFlowBrickNeighbor(int bx, int by, int bz) { return uint32_t((bx + 1) + 3 * ((by + 1) + 3 * (bz + 1))); }

struct SparseFlowRegion {
    bool useCorridor = false;
    std::vector<NavVoxel> corridor;   // sorted, unique brick keys (useCorridor)
    int32_t brickRadius = -1;         // >= 0: Chebyshev brick distance from a goal brick
    uint32_t maxBricks = 65536;       // stored-brick cap (<= kSparseFlowMaxBricks)
    bool bounded() const { return useCorridor || brickRadius >= 0; }
};

// Off-mesh links over a voxel table: node id i <-> voxels[i]. `links` must outlive the field (switch links with
// GridLinks::setEnabled, then call update with the switched link ids).
struct SparseFlowLinks {
    std::vector<NavVoxel> voxels;
    const GridLinks* links = nullptr;
    bool active() const { return links && !links->empty(); }
};

struct SparseFlowSample {
    bool valid = false;          // the position lies in a reached voxel
    bool atGoal = false;         // ... which is a goal voxel
    NavVoxel voxel{}, next{};
    uint32_t value = kSparseFlowInfinity, code = kSparseFlowNone;
    uint32_t linkEdge = kLinkInfinity;   // GridLinks edge when the move is a link
    Vec3 target{};               // centre of the next voxel (link: its end voxel)
    Vec3 direction{};            // unit vector from the voxel centre toward target (zero at goals)
};

namespace sparse_flow_detail {
struct KeyHash {
    std::size_t operator()(const NavVoxel& k) const {
        uint64_t h = uint64_t(uint32_t(k[0])) * 0x9E3779B97F4A7C15ull;
        h ^= uint64_t(uint32_t(k[1])) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        h ^= uint64_t(uint32_t(k[2])) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
        return std::size_t(h);
    }
};
inline bool brickOverlapsBounds(const SparseNavVolume& vol, NavVoxel key) {
    for (int a = 0; a < 3; ++a) {
        const int64_t b0 = int64_t(key[std::size_t(a)]) * kNavBrick, b1 = b0 + kNavBrick;
        if (b1 <= vol.lo[std::size_t(a)] || b0 >= vol.hi[std::size_t(a)]) return false;
    }
    return true;
}
inline int32_t brickChebyshev(NavVoxel a, NavVoxel b) {
    return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
}
inline bool regionAllows(const SparseNavVolume& vol, const SparseFlowRegion& r, const std::vector<NavVoxel>& goalBricks, NavVoxel key) {
    if (!brickOverlapsBounds(vol, key)) return false;
    if (r.useCorridor && !std::binary_search(r.corridor.begin(), r.corridor.end(), key)) return false;
    if (r.brickRadius >= 0) {
        bool near = false;
        for (const auto& g : goalBricks) if (brickChebyshev(g, key) <= r.brickRadius) { near = true; break; }
        if (!near) return false;
    }
    return true;
}
// Solid mask of one brick (bit set = solid), out-of-bounds voxels included.
inline std::array<uint32_t, kNavBrickMaskWords> brickMask(const SparseNavVolume& vol, NavVoxel key) {
    std::array<uint32_t, kNavBrickMaskWords> m{};
    const int64_t b = vol.findBrick(key);
    const NavBrickState s = b < 0 ? (vol.backgroundSolid ? NavBrickState::Solid : NavBrickState::Free) : vol.states[std::size_t(b)];
    if (s == NavBrickState::Solid) m.fill(0xffffffffu);
    else if (s == NavBrickState::Mixed) for (uint32_t w = 0; w < kNavBrickMaskWords; ++w) m[w] = vol.masks[vol.maskOffset[std::size_t(b)] + w];
    bool fullyInside = true;
    for (int a = 0; a < 3; ++a) {
        const int64_t b0 = int64_t(key[std::size_t(a)]) * kNavBrick;
        if (b0 < vol.lo[std::size_t(a)] || b0 + kNavBrick > vol.hi[std::size_t(a)]) fullyInside = false;
    }
    if (!fullyInside)
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if (!vol.inside(navVoxelOf(key, l))) m[l >> 5] |= 1u << (l & 31u);
    return m;
}
inline std::vector<NavVoxel> goalBricksOf(const SparseNavVolume& vol, std::span<const NavVoxel> goals) {
    std::vector<NavVoxel> b;
    for (const auto& g : goals) if (vol.inside(g)) b.push_back(navBrickOf(g));
    std::sort(b.begin(), b.end());
    b.erase(std::unique(b.begin(), b.end()), b.end());
    return b;
}
inline int64_t floorDiv(int64_t a, int64_t b) { const int64_t q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }
} // namespace sparse_flow_detail

// Corridor of bricks along a route of voxels (consecutive points joined by a brick-space line), widened by `widen`
// bricks (Chebyshev). Sorted and unique, ready for SparseFlowRegion::corridor.
inline std::vector<NavVoxel> sparseFlowCorridor(std::span<const NavVoxel> route, int32_t widen) {
    std::vector<NavVoxel> line;
    for (std::size_t i = 0; i < route.size(); ++i) {
        const NavVoxel b = navBrickOf(route[i]);
        if (i == 0) { line.push_back(b); continue; }
        const NavVoxel a = navBrickOf(route[i - 1]);
        const int64_t n = sparse_flow_detail::brickChebyshev(a, b);
        for (int64_t s = 1; s <= n; ++s) {
            NavVoxel p{};
            for (int ax = 0; ax < 3; ++ax) {
                const int64_t d = int64_t(b[std::size_t(ax)]) - a[std::size_t(ax)];
                p[std::size_t(ax)] = int32_t(a[std::size_t(ax)] + sparse_flow_detail::floorDiv(2 * d * s + n, 2 * n));
            }
            line.push_back(p);
        }
    }
    std::sort(line.begin(), line.end());
    line.erase(std::unique(line.begin(), line.end()), line.end());
    if (widen <= 0) return line;
    std::vector<NavVoxel> out;
    out.reserve(line.size() * std::size_t(2 * widen + 1) * std::size_t(2 * widen + 1));
    for (const auto& b : line)
        for (int32_t z = -widen; z <= widen; ++z) for (int32_t y = -widen; y <= widen; ++y) for (int32_t x = -widen; x <= widen; ++x)
            out.push_back({b[0] + x, b[1] + y, b[2] + z});
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Every brick a field with this region may touch that is not entirely solid, sorted (the slots of the GPU twin).
// nullopt when the region is unbounded or holds more than region.maxBricks such bricks.
inline std::optional<std::vector<NavVoxel>> sparseFlowCandidateBricks(const SparseNavVolume& vol, std::span<const NavVoxel> goals,
                                                                     const SparseFlowRegion& region) {
    using namespace sparse_flow_detail;
    if (!region.bounded()) return std::nullopt;
    const auto gb = goalBricksOf(vol, goals);
    std::vector<NavVoxel> cand;
    auto consider = [&](NavVoxel k) {
        if (regionAllows(vol, region, gb, k) && vol.brickState(k) != NavBrickState::Solid) cand.push_back(k);
    };
    if (region.useCorridor) {
        for (const auto& k : region.corridor) consider(k);
    } else {
        const NavVoxel blo = navBrickOf(vol.lo), bhi = navBrickOf({vol.hi[0] - 1, vol.hi[1] - 1, vol.hi[2] - 1});
        for (const auto& g : gb) {
            NavVoxel a{}, b{};
            uint64_t n = 1;
            for (int ax = 0; ax < 3; ++ax) {
                a[std::size_t(ax)] = std::max(blo[std::size_t(ax)], g[std::size_t(ax)] - region.brickRadius);
                b[std::size_t(ax)] = std::min(bhi[std::size_t(ax)], g[std::size_t(ax)] + region.brickRadius);
                if (b[std::size_t(ax)] < a[std::size_t(ax)]) n = 0;
                else n *= uint64_t(b[std::size_t(ax)] - a[std::size_t(ax)] + 1);
            }
            if (n > (uint64_t(1) << 24)) return std::nullopt;
            if (!n) continue;
            for (int32_t x = a[0]; x <= b[0]; ++x) for (int32_t y = a[1]; y <= b[1]; ++y) for (int32_t z = a[2]; z <= b[2]; ++z) consider({x, y, z});
        }
        std::sort(cand.begin(), cand.end());
        cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
    }
    if (cand.size() > region.maxBricks) return std::nullopt;
    return cand;
}

class SparseVolumeFlowField {
public:
    // Builds the field. Goals outside the bounds are ignored; solid goals or goals outside the region seed nothing.
    // Returns false on invalid input (bad link table, maxBricks too large) or overflow (more than maxBricks bricks).
    bool build(const SparseNavVolume& vol, std::span<const NavVoxel> goals, const SparseFlowRegion& region = {},
               const SparseFlowLinks& links = {}) {
        clear();
        if (region.maxBricks > kSparseFlowMaxBricks) return false;
        if (region.useCorridor && !std::is_sorted(region.corridor.begin(), region.corridor.end())) return false;
        if (!setLinks(links)) return false;
        origin_ = vol.origin; cell_ = vol.cell; lo_ = vol.lo; hi_ = vol.hi;
        region_ = region;
        for (const auto& g : goals) if (vol.inside(g)) goals_.push_back(g);
        std::sort(goals_.begin(), goals_.end());
        goals_.erase(std::unique(goals_.begin(), goals_.end()), goals_.end());
        goalBricks_ = sparse_flow_detail::goalBricksOf(vol, goals_);
        vol_ = &vol;
        std::vector<std::pair<uint32_t, uint32_t>> seeds;
        for (const auto& g : goals_) {
            if (fieldSolid(g)) continue;
            const uint32_t s = ensureSlot(navBrickOf(g));
            if (s != kSparseFlowInfinity) seeds.push_back({s * kNavBrickVoxels + navLocalIndex(g), 0u});
        }
        runDijkstra(seeds, nullptr);
        if (overflow_) { vol_ = nullptr; return false; }
        compact(nullptr);
        dirs_.assign(values_.size(), kSparseFlowNone);
        for (uint32_t s = 0; s < keys_.size(); ++s) directionsOf(s);
        vol_ = nullptr;
        built_ = true;
        return true;
    }

    // Repairs the field after the bricks `changedBricks` of the volume changed (vol is the new volume) and/or the
    // links `changedLinks` (GridLinks link indices) were switched. See the header comment for the guarantee.
    bool update(const SparseNavVolume& vol, std::span<const NavVoxel> changedBricks, std::span<const uint32_t> changedLinks = {}) {
        if (!built_ || vol.lo != lo_ || vol.hi != hi_ || !(vol.origin == origin_) || vol.cell != cell_) return false;
        vol_ = &vol;
        std::vector<NavVoxel> changed(changedBricks.begin(), changedBricks.end());
        if (links_.active())
            for (uint32_t li : changedLinks) {
                if (li >= links_.links->linkCount()) continue;
                const auto& l = links_.links->link(li);
                changed.push_back(navBrickOf(links_.voxels[l.from]));
                changed.push_back(navBrickOf(links_.voxels[l.to]));
            }
        std::sort(changed.begin(), changed.end());
        changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
        auto isChanged = [&](NavVoxel v) { return std::binary_search(changed.begin(), changed.end(), navBrickOf(v)); };
        // new masks for stored changed bricks
        for (const auto& k : changed) {
            const auto it = slotOf_.find(k);
            if (it == slotOf_.end()) continue;
            const auto m = sparse_flow_detail::brickMask(vol, k);
            std::copy(m.begin(), m.end(), masks_.begin() + std::ptrdiff_t(std::size_t(it->second) * kNavBrickMaskWords));
        }
        rebuildNeighbors();   // drops the solid / open classes cached against the old volume
        // taint: changed voxels and every voxel whose descent chain touches them (successors have smaller values)
        std::vector<std::pair<uint32_t, uint32_t>> order;
        for (uint32_t g = 0; g < values_.size(); ++g) if (values_[g] != kSparseFlowInfinity) order.push_back({values_[g], g});
        std::sort(order.begin(), order.end());
        std::vector<uint8_t> taint(values_.size(), 0);
        for (const auto& [val, g] : order) {
            const NavVoxel v = voxelAt(g);
            bool t = isChanged(v);
            if (!t && val > 0) {
                const uint32_t d = dirs_[g];
                if (d < kSparseFlowLink) {
                    const auto& st = kSparseFlowSteps[d];
                    const NavVoxel n{v[0] + st.dx, v[1] + st.dy, v[2] + st.dz};
                    t = isChanged(n) || (st.dx && isChanged({v[0] + st.dx, v[1], v[2]})) || (st.dy && isChanged({v[0], v[1] + st.dy, v[2]})) ||
                        (st.dz && isChanged({v[0], v[1], v[2] + st.dz}));
                    if (!t) { const uint32_t ng = globalIndex(n); t = ng == kSparseFlowInfinity || taint[ng]; }
                } else if (d != kSparseFlowNone && links_.active()) {
                    const uint32_t ng = globalIndex(links_.voxels[links_.links->edge(d - kSparseFlowLink).to]);
                    t = ng == kSparseFlowInfinity || taint[ng];
                } else {
                    t = true;
                }
            }
            taint[g] = t;
        }
        dirty_.assign(keys_.size(), 0);
        for (const auto& k : changed) { const auto it = slotOf_.find(k); if (it != slotOf_.end()) dirty_[it->second] = 1; }
        // seeds: untainted reached voxels next to a tainted voxel or a changed brick, link ends of tainted sources
        std::vector<uint8_t> seed(values_.size(), 0);
        auto mark = [&](NavVoxel n) {
            const uint32_t ng = globalIndex(n);
            if (ng != kSparseFlowInfinity && !taint[ng] && values_[ng] != kSparseFlowInfinity) seed[ng] = 1;
        };
        for (const auto& [val, g] : order) {
            if (!taint[g]) continue;
            dirty_[g / kNavBrickVoxels] = 1;
            const NavVoxel v = voxelAt(g);
            for (const auto& st : kSparseFlowSteps) mark({v[0] + st.dx, v[1] + st.dy, v[2] + st.dz});
        }
        for (const auto& k : changed)
            for (int32_t z = -1; z <= kNavBrick; ++z) for (int32_t y = -1; y <= kNavBrick; ++y) for (int32_t x = -1; x <= kNavBrick; ++x)
                mark({k[0] * kNavBrick + x, k[1] * kNavBrick + y, k[2] * kNavBrick + z});
        if (links_.active())
            for (const auto& e : links_.links->edges()) {
                const NavVoxel f = links_.voxels[e.from];
                const uint32_t fg = globalIndex(f);
                if (isChanged(f) || (fg != kSparseFlowInfinity && taint[fg])) mark(links_.voxels[e.to]);
            }
        std::vector<std::pair<uint32_t, uint32_t>> seeds;
        for (uint32_t g = 0; g < values_.size(); ++g) {
            if (taint[g]) values_[g] = kSparseFlowInfinity;
            else if (seed[g]) { seeds.push_back({g, values_[g]}); values_[g] = kSparseFlowInfinity; }
        }
        for (const auto& g : goals_) {
            if (fieldSolid(g)) continue;
            const uint32_t s = ensureSlot(navBrickOf(g));
            if (s == kSparseFlowInfinity) continue;
            const uint32_t gi = s * kNavBrickVoxels + navLocalIndex(g);
            values_[gi] = kSparseFlowInfinity;
            seeds.push_back({gi, 0u});
        }
        runDijkstra(seeds, &dirty_);
        if (overflow_) { built_ = false; vol_ = nullptr; return false; }
        std::vector<NavVoxel> dirtyKeys;
        for (uint32_t s = 0; s < keys_.size(); ++s) if (dirty_[s]) dirtyKeys.push_back(keys_[s]);
        dirtyKeys.insert(dirtyKeys.end(), changed.begin(), changed.end());
        compact(&dirs_);
        // directions: dirty bricks and their 26 neighbour bricks, plus every link source voxel
        std::vector<NavVoxel> redo;
        for (const auto& k : dirtyKeys)
            for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) redo.push_back({k[0] + x, k[1] + y, k[2] + z});
        std::sort(redo.begin(), redo.end());
        redo.erase(std::unique(redo.begin(), redo.end()), redo.end());
        for (const auto& k : redo) { const auto it = slotOf_.find(k); if (it != slotOf_.end()) directionsOf(it->second); }
        if (links_.active())
            for (const auto& v : links_.voxels) {
                const uint32_t g = globalIndex(v);
                if (g != kSparseFlowInfinity) dirs_[g] = directionAt(g);
            }
        vol_ = nullptr;
        return true;
    }

    bool built() const { return built_; }
    bool overflow() const { return overflow_; }
    std::size_t brickCount() const { return keys_.size(); }
    const std::vector<NavVoxel>& brickKeys() const { return keys_; }
    // Per stored brick (brickKeys order): 512 values / codes, local index lx + 8 * (ly + 8 * lz).
    std::span<const uint32_t> brickValues(std::size_t b) const { return {values_.data() + b * kNavBrickVoxels, kNavBrickVoxels}; }
    std::span<const uint32_t> brickDirections(std::size_t b) const { return {dirs_.data() + b * kNavBrickVoxels, kNavBrickVoxels}; }
    const std::vector<NavVoxel>& goals() const { return goals_; }
    const SparseFlowRegion& region() const { return region_; }
    uint64_t lastSettled() const { return settled_; }   // Dijkstra expansions of the last build / update
    std::size_t bytes() const {
        return sizeof(*this) + keys_.capacity() * sizeof(NavVoxel) + values_.capacity() * 4 + dirs_.capacity() * 4 + masks_.capacity() * 4 + nbr_.capacity() * 4 +
               slotOf_.size() * (sizeof(NavVoxel) + sizeof(uint32_t) + 2 * sizeof(void*)) + slotOf_.bucket_count() * sizeof(void*) +
               dirty_.capacity() + links_.voxels.capacity() * sizeof(NavVoxel) + linkIndex_.capacity() * sizeof(std::pair<NavVoxel, uint32_t>);
    }

    uint32_t value(NavVoxel v) const { const uint32_t g = globalIndex(v); return g == kSparseFlowInfinity ? kSparseFlowInfinity : values_[g]; }
    uint32_t direction(NavVoxel v) const { const uint32_t g = globalIndex(v); return g == kSparseFlowInfinity ? kSparseFlowNone : dirs_[g]; }
    // The voxel the direction code of v leads to (nullopt at goals, solid or unreached voxels).
    std::optional<NavVoxel> next(NavVoxel v) const {
        const uint32_t d = direction(v);
        if (d == kSparseFlowNone) return std::nullopt;
        if (d < kSparseFlowLink) { const auto& s = kSparseFlowSteps[d]; return NavVoxel{v[0] + s.dx, v[1] + s.dy, v[2] + s.dz}; }
        return links_.voxels[links_.links->edge(d - kSparseFlowLink).to];
    }
    // Direction for an agent at p (Q47.16 world position, the volume's origin and cell).
    SparseFlowSample sample(Vec3 p) const {
        SparseFlowSample s;
        const auto r = (p - origin_) / cell_;
        const NavVoxel v{int32_t(r.x.floorInt()), int32_t(r.y.floorInt()), int32_t(r.z.floorInt())};
        for (int a = 0; a < 3; ++a) if (v[std::size_t(a)] < lo_[std::size_t(a)] || v[std::size_t(a)] >= hi_[std::size_t(a)]) return s;
        const uint32_t g = globalIndex(v);
        if (g == kSparseFlowInfinity || values_[g] == kSparseFlowInfinity) return s;
        s.valid = true; s.voxel = v; s.value = values_[g]; s.code = dirs_[g];
        if (s.value == 0) { s.atGoal = true; s.next = v; s.target = center(v); return s; }
        if (s.code == kSparseFlowNone) return s;
        if (s.code >= kSparseFlowLink) s.linkEdge = s.code - kSparseFlowLink;
        s.next = *next(v);
        s.target = center(s.next);
        const Vec3 d = s.target - center(v);
        const Fixed len = d.length();
        if (len > Fixed{}) s.direction = d / len;
        return s;
    }
    Vec3 center(NavVoxel v) const { return origin_ + Vec3{cell_ * v[0], cell_ * v[1], cell_ * v[2]} + Vec3{cell_ / 2, cell_ / 2, cell_ / 2}; }

private:
    using Map = std::unordered_map<NavVoxel, uint32_t, sparse_flow_detail::KeyHash>;
    const SparseNavVolume* vol_ = nullptr;   // only during build / update
    Vec3 origin_{};
    Fixed cell_ = Fixed::fromInt(1);
    NavVoxel lo_{}, hi_{};
    SparseFlowRegion region_;
    std::vector<NavVoxel> goals_, goalBricks_;
    SparseFlowLinks links_;
    std::vector<std::pair<NavVoxel, uint32_t>> linkIndex_;   // sorted (voxel, node id)
    std::vector<NavVoxel> keys_;
    Map slotOf_;
    std::vector<uint32_t> masks_, values_, dirs_;
    std::vector<uint32_t> nbr_;   // 27 per slot: neighbour brick slot, or kNbrSolid / kNbrOpen / kNbrUnknown
    std::vector<uint8_t> dirty_;
    bool built_ = false, overflow_ = false;
    uint64_t settled_ = 0;

    void clear() {
        vol_ = nullptr; goals_.clear(); goalBricks_.clear(); links_ = {}; linkIndex_.clear();
        keys_.clear(); slotOf_.clear(); masks_.clear(); values_.clear(); dirs_.clear(); nbr_.clear(); dirty_.clear();
        built_ = false; overflow_ = false; settled_ = 0;
    }
    bool setLinks(const SparseFlowLinks& l) {
        if (!l.active()) return true;
        if (l.links->nodes() != l.voxels.size()) return false;
        links_ = l;
        for (uint32_t i = 0; i < l.voxels.size(); ++i) linkIndex_.push_back({l.voxels[i], i});
        std::sort(linkIndex_.begin(), linkIndex_.end());
        for (std::size_t i = 1; i < linkIndex_.size(); ++i) if (linkIndex_[i].first == linkIndex_[i - 1].first) return false;
        return true;
    }
    uint32_t linkNode(NavVoxel v) const {
        auto it = std::lower_bound(linkIndex_.begin(), linkIndex_.end(), std::pair<NavVoxel, uint32_t>{v, 0u});
        return (it != linkIndex_.end() && it->first == v) ? it->second : kLinkInfinity;
    }
    uint32_t globalIndex(NavVoxel v) const {
        const auto it = slotOf_.find(navBrickOf(v));
        return it == slotOf_.end() ? kSparseFlowInfinity : it->second * kNavBrickVoxels + navLocalIndex(v);
    }
    NavVoxel voxelAt(uint32_t g) const { return navVoxelOf(keys_[g / kNavBrickVoxels], g % kNavBrickVoxels); }
    bool maskSolid(uint32_t slot, uint32_t l) const { return (masks_[std::size_t(slot) * kNavBrickMaskWords + (l >> 5)] >> (l & 31u)) & 1u; }
    // Solid for the field: outside the bounds or the region, or solid in the volume.
    bool fieldSolid(NavVoxel v) const {
        const NavVoxel k = navBrickOf(v);
        const auto it = slotOf_.find(k);
        if (it != slotOf_.end()) return maskSolid(it->second, navLocalIndex(v));
        if (!sparse_flow_detail::regionAllows(*vol_, region_, goalBricks_, k)) return true;
        return vol_->solid(v);
    }
    // Slot-relative access: voxel (x, y, z) in -1..8 local coordinates of slot s's brick. Neighbour bricks are cached
    // in nbr_ (allocated slots exact; others classified once per build / update as solid for the field or open).
    static constexpr uint32_t kNbrUnknown = 0xffffffffu, kNbrSolid = 0xfffffffeu, kNbrOpen = 0xfffffffdu;
    struct Loc { uint32_t slot, local; NavVoxel key; };
    Loc locate(uint32_t s, int x, int y, int z) {
        const int bx = x < 0 ? -1 : (x > 7 ? 1 : 0), by = y < 0 ? -1 : (y > 7 ? 1 : 0), bz = z < 0 ? -1 : (z > 7 ? 1 : 0);
        Loc c{s, uint32_t(x - 8 * bx) + 8u * (uint32_t(y - 8 * by) + 8u * uint32_t(z - 8 * bz)), {keys_[s][0] + bx, keys_[s][1] + by, keys_[s][2] + bz}};
        if (bx | by | bz) {
            uint32_t& e = nbr_[std::size_t(s) * 27 + sparseFlowBrickNeighbor(bx, by, bz)];
            if (e == kNbrUnknown) {
                // not allocated (allocation fills the tables): fully solid for the field, or open
                bool solid = !sparse_flow_detail::regionAllows(*vol_, region_, goalBricks_, c.key);
                if (!solid) { const auto m = sparse_flow_detail::brickMask(*vol_, c.key); solid = std::all_of(m.begin(), m.end(), [](uint32_t w) { return w == 0xffffffffu; }); }
                e = solid ? kNbrSolid : kNbrOpen;
            }
            c.slot = e;
        }
        return c;
    }
    bool solidRel(uint32_t s, int x, int y, int z) {
        const Loc c = locate(s, x, y, z);
        if (c.slot < kNbrOpen) return maskSolid(c.slot, c.local);
        if (c.slot == kNbrSolid) return true;
        return vol_->solid(navVoxelOf(c.key, c.local));   // open, not allocated: region allows it
    }
    // 27-bit solid mask of the 3x3x3 neighbourhood of local voxel (x, y, z) of slot s (every voxel a step from or
    // to the centre reads, corners included, lies in it).
    uint32_t neighborhood(uint32_t s, int x, int y, int z) {
        uint32_t m = 0;
        for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
            if (solidRel(s, x + dx, y + dy, z + dz)) m |= sparseFlowNbBit(dx, dy, dz);
        return m;
    }
    void rebuildNeighbors() {
        nbr_.assign(keys_.size() * 27, kNbrUnknown);
        for (uint32_t s = 0; s < keys_.size(); ++s)
            for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
                const auto jt = slotOf_.find({keys_[s][0] + x, keys_[s][1] + y, keys_[s][2] + z});
                if (jt != slotOf_.end()) nbr_[std::size_t(s) * 27 + sparseFlowBrickNeighbor(x, y, z)] = jt->second;
            }
    }
    uint32_t ensureSlot(NavVoxel key) {
        const auto it = slotOf_.find(key);
        if (it != slotOf_.end()) return it->second;
        if (keys_.size() >= region_.maxBricks) { overflow_ = true; return kSparseFlowInfinity; }
        const uint32_t s = uint32_t(keys_.size());
        keys_.push_back(key);
        slotOf_.emplace(key, s);
        const auto m = sparse_flow_detail::brickMask(*vol_, key);
        masks_.insert(masks_.end(), m.begin(), m.end());
        nbr_.resize(nbr_.size() + 27, kNbrUnknown);
        for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
            const uint32_t o = sparseFlowBrickNeighbor(x, y, z);
            const auto jt = slotOf_.find({key[0] + x, key[1] + y, key[2] + z});
            if (jt == slotOf_.end()) continue;
            nbr_[std::size_t(s) * 27 + o] = jt->second;
            nbr_[std::size_t(jt->second) * 27 + (26 - o)] = s;
        }
        values_.resize(values_.size() + kNavBrickVoxels, kSparseFlowInfinity);
        if (!dirs_.empty()) dirs_.resize(values_.size(), kSparseFlowNone);
        if (!dirty_.empty() || built_) dirty_.resize(keys_.size(), 1);
        return s;
    }
    void runDijkstra(const std::vector<std::pair<uint32_t, uint32_t>>& seeds, std::vector<uint8_t>* dirty) {
        settled_ = 0;
        integerDijkstra<uint32_t>(values_, seeds, [&](uint32_t gu, auto&& visit) {
            ++settled_;
            if (dirty) (*dirty)[gu / kNavBrickVoxels] = 1;
            const uint32_t us = gu / kNavBrickVoxels, ul = gu % kNavBrickVoxels;
            const int ux = int(ul & 7u), uy = int((ul >> 3) & 7u), uz = int(ul >> 6);
            const uint32_t nb = neighborhood(us, ux, uy, uz);
            // predecessors: voxels `from` with a legal forward step from -> u
            for (uint32_t k = 0; k < 26; ++k) {
                if (nb & kSparseFlowStepMasks.reverse[k]) continue;
                const auto& s = kSparseFlowSteps[k];
                const int fx = ux - s.dx, fy = uy - s.dy, fz = uz - s.dz;
                const Loc c = locate(us, fx, fy, fz);
                const uint32_t fs = c.slot < kNbrOpen ? c.slot : ensureSlot(c.key);
                if (fs == kSparseFlowInfinity) continue;
                visit(fs * kNavBrickVoxels + c.local, uint32_t(s.cost));
            }
            const NavVoxel u = voxelAt(gu);
            if (!links_.active()) return;
            const uint32_t node = linkNode(u);
            if (node == kLinkInfinity) return;
            links_.links->forIn(node, [&](uint32_t e) {
                if (!links_.links->enabled(e)) return;
                const auto& x = links_.links->edge(e);
                const NavVoxel from = links_.voxels[x.from];
                if (fieldSolid(from)) return;
                const uint32_t fs = ensureSlot(navBrickOf(from));
                if (fs == kSparseFlowInfinity) return;
                visit(fs * kNavBrickVoxels + navLocalIndex(from), x.cost);
            });
        });
    }
    // Drops bricks without a reached voxel and sorts the rest by key (dirs follow when given).
    void compact(std::vector<uint32_t>* dirs) {
        std::vector<uint32_t> keep;
        for (uint32_t s = 0; s < keys_.size(); ++s)
            for (uint32_t l = 0; l < kNavBrickVoxels; ++l)
                if (values_[std::size_t(s) * kNavBrickVoxels + l] != kSparseFlowInfinity) { keep.push_back(s); break; }
        std::sort(keep.begin(), keep.end(), [&](uint32_t a, uint32_t b) { return keys_[a] < keys_[b]; });
        std::vector<NavVoxel> k2;
        std::vector<uint32_t> m2, v2, d2;
        k2.reserve(keep.size()); m2.reserve(keep.size() * kNavBrickMaskWords); v2.reserve(keep.size() * kNavBrickVoxels);
        if (dirs) d2.reserve(keep.size() * kNavBrickVoxels);
        for (uint32_t s : keep) {
            k2.push_back(keys_[s]);
            m2.insert(m2.end(), masks_.begin() + std::ptrdiff_t(std::size_t(s) * kNavBrickMaskWords), masks_.begin() + std::ptrdiff_t(std::size_t(s + 1) * kNavBrickMaskWords));
            v2.insert(v2.end(), values_.begin() + std::ptrdiff_t(std::size_t(s) * kNavBrickVoxels), values_.begin() + std::ptrdiff_t(std::size_t(s + 1) * kNavBrickVoxels));
            if (dirs) d2.insert(d2.end(), dirs->begin() + std::ptrdiff_t(std::size_t(s) * kNavBrickVoxels), dirs->begin() + std::ptrdiff_t(std::size_t(s + 1) * kNavBrickVoxels));
        }
        keys_ = std::move(k2); masks_ = std::move(m2); values_ = std::move(v2);
        if (dirs) *dirs = std::move(d2);
        slotOf_.clear();
        slotOf_.reserve(keys_.size());
        for (uint32_t s = 0; s < keys_.size(); ++s) slotOf_.emplace(keys_[s], s);
        rebuildNeighbors();
        dirty_.clear();
    }
    uint32_t valueAt(NavVoxel v) const { const uint32_t g = globalIndex(v); return g == kSparseFlowInfinity ? kSparseFlowInfinity : values_[g]; }
    uint32_t directionAt(uint32_t g) {
        const uint32_t vx = values_[g];
        if (vx == 0 || vx == kSparseFlowInfinity || maskSolid(g / kNavBrickVoxels, g % kNavBrickVoxels)) return kSparseFlowNone;
        const NavVoxel v = voxelAt(g);
        const uint32_t vs = g / kNavBrickVoxels, vl = g % kNavBrickVoxels;
        const int x = int(vl & 7u), y = int((vl >> 3) & 7u), z = int(vl >> 6);
        const uint32_t nb = neighborhood(vs, x, y, z);
        uint64_t best = ~0ull;
        uint32_t d = kSparseFlowNone;
        for (uint32_t k = 0; k < 26; ++k) {
            const auto& s = kSparseFlowSteps[k];
            if (nb & kSparseFlowStepMasks.forward[k]) continue;
            const Loc c = locate(vs, x + s.dx, y + s.dy, z + s.dz);
            const uint32_t vn = c.slot < kNbrOpen ? values_[std::size_t(c.slot) * kNavBrickVoxels + c.local] : kSparseFlowInfinity;
            if (vn == kSparseFlowInfinity) continue;
            const uint64_t t = uint64_t(vn) + s.cost;
            if (t < best) { best = t; d = k; }
        }
        if (links_.active()) {
            const uint32_t node = linkNode(v);
            if (node != kLinkInfinity)
                links_.links->forOut(node, [&](uint32_t e) {
                    if (!links_.links->enabled(e)) return;
                    const auto& x = links_.links->edge(e);
                    const uint32_t vt = valueAt(links_.voxels[x.to]);
                    if (vt == kSparseFlowInfinity) return;
                    const uint64_t t = uint64_t(vt) + x.cost;
                    if (t < best) { best = t; d = kSparseFlowLink + e; }
                });
        }
        return d;
    }
    void directionsOf(uint32_t slot) {
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) dirs_[std::size_t(slot) * kNavBrickVoxels + l] = directionAt(slot * kNavBrickVoxels + l);
    }
};

} // namespace aiverse::nav
