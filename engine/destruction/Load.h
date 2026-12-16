// SHATTER D3: area damage and load paths, CPU reference of two GPU twins (engine/destruction/GpuDestructionLoad.h).
//
// Both kernels are pure 32-bit integer arithmetic over quantized inputs, so the GPU result is bit-identical to this
// reference in either numeric mode (the twin check is BitExact). Quantization from Real happens once on the CPU.
//
// Area damage. Chunk boxes and request centres are quantized to Q8 (1/256 m) inside +-2^30 (+-4194 km), the radius to
// 1..32768 (128 m). Per (chunk, request): e = distance from the centre to the box per axis, d2 = sum e^2 (< 2^32);
// a chunk is hit when d2 < R^2 with weight w = 65535 * (R^2 - d2) / R^2 (computed on R^2 >> k to stay in 32 bits);
// raw = amount * w / 65536 (split into 16-bit halves), hit = raw - armor (never below 0). Hits of all requests add
// up with saturation at 2^32 - 1.
//
// Load paths. Active chunks and their valid bonds form a graph. Breadth-first layers from the anchors give each
// supported chunk a level and a parent: the lowest-index neighbour one layer closer to an anchor. Load starts as the
// chunk's mass and flows to the parent, deepest layer first (integer sums, order independent). The load of a chunk
// is the weight that its parent bond carries; unsupported chunks keep level/parent 0xffffffff and their own mass.
// Masses are capped at 2^19 and chunks at 4096, so loads stay below 2^31.
//
// Shared load (Settings::sharedLoad, loadPathsReference(g, true)): levels and parents as above, but a chunk's load
// is split over all its supports (its neighbours one layer closer to an anchor): each takes load / k and the lowest
// support also the remainder. A slab on four columns puts a quarter on each, a column carries what stands on it.
// Gravity: when the graph has heights (the quantized bottom of each chunk, biased to unsigned), a neighbour j can
// support i only when height[j] <= height[i]: a slab rests on the column under it and never hangs from the column
// above it (columns carry no tension), a wall panel leans on a column of the same storey.
//
// Bending (Settings::bendingLoad, bendingStress): equal shares only balance when the supports sit around the point
// the load acts at. With boxes in the graph (Q8) every chunk's load acts at its load centre: its own mass at its
// box centre, the share of each chunk resting on it at the middle of their contact patch (plan x, z). While that
// centre lies over the supports (inside the hull of their contact patches) statics finds forces without bending.
// Outside it, the moment M = load * d (d: distance from the centre to that hull) is carried by the support joints as
// bending over the chunk's height h, so each support bond carries share + M / (k * h). A slab that lost the column under one corner while the column of the
// storey above still stands on that corner is held only at the far side: its joints see the moment and tear, the
// bay over the lost column comes down and the bays around it keep standing.
#pragma once
#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <vector>

namespace aiverse::destruction {

inline constexpr std::uint32_t kNone = 0xffffffffu;
inline constexpr std::int32_t kMaxQuantized = 1 << 30;
inline constexpr std::uint32_t kMaxAreaRadius = 32768;  // Q8, 128 m
inline constexpr std::uint32_t kMaxAreaAmount = 1u << 30;
inline constexpr std::uint32_t kMaxChunkMass = 1u << 19;
inline constexpr std::uint32_t kMaxLoadChunks = 4096;
inline constexpr std::uint32_t kMaxAreaRequests = 64;
inline constexpr std::uint32_t kLoadRounds = 64;  // sever-and-solve rounds per tick (Destruction.h loadStage)
inline constexpr std::int64_t kMaxBendingExtent = 1 << 16;  // Q8: a chunk at most 256 m across for bending

struct alignas(16) AreaChunk {
    std::array<std::int32_t, 4> lo{};  // x, y, z (Q8), armor (w, as int32 bits of a uint32)
    std::array<std::int32_t, 4> hi{};  // x, y, z (Q8), active flag (1) in w
};
static_assert(sizeof(AreaChunk) == 32);
struct alignas(16) AreaRequest {
    std::array<std::int32_t, 4> centre{};  // x, y, z (Q8), radius (Q8) in w
    std::array<std::uint32_t, 4> amount{}; // amount in x
};
static_assert(sizeof(AreaRequest) == 32);

inline std::uint32_t bitLength(std::uint32_t v) {
    std::uint32_t n = 0;
    while (v) {
        ++n;
        v >>= 1;
    }
    return n;
}
inline std::uint32_t axisGap(std::int32_t c, std::int32_t lo, std::int32_t hi) {
    if (c < lo) return static_cast<std::uint32_t>(lo - c);
    if (c > hi) return static_cast<std::uint32_t>(c - hi);
    return 0;
}
// One request on one chunk. Inputs must be validated (|coordinates| <= 2^30, radius 1..32768, amount <= 2^30).
inline std::uint32_t areaHit(const AreaChunk& c, const AreaRequest& r) {
    if (c.hi[3] != 1) return 0;
    const std::uint32_t radius = static_cast<std::uint32_t>(r.centre[3]);
    const std::uint32_t ex = axisGap(r.centre[0], c.lo[0], c.hi[0]);
    const std::uint32_t ey = axisGap(r.centre[1], c.lo[1], c.hi[1]);
    const std::uint32_t ez = axisGap(r.centre[2], c.lo[2], c.hi[2]);
    if (ex >= radius || ey >= radius || ez >= radius) return 0;
    const std::uint32_t r2 = radius * radius, d2 = ex * ex + ey * ey + ez * ez;
    if (d2 >= r2) return 0;
    const std::uint32_t k = r2 >= 65536u ? bitLength(r2) - 16 : 0;
    const std::uint32_t w = std::min<std::uint32_t>(65535u, ((r2 - d2) >> k) * 65535u / (r2 >> k));
    const std::uint32_t amount = r.amount[0];
    const std::uint32_t raw = (amount >> 16) * w + (((amount & 0xffffu) * w) >> 16);
    const std::uint32_t armor = static_cast<std::uint32_t>(c.lo[3]);
    return raw > armor ? raw - armor : 0;
}
inline std::uint32_t saturatingAdd(std::uint32_t a, std::uint32_t b) { return a > kNone - b ? kNone : a + b; }

inline std::vector<std::uint32_t> areaDamageReference(const std::vector<AreaChunk>& chunks,
                                                      const std::vector<AreaRequest>& requests) {
    std::vector<std::uint32_t> hits(chunks.size(), 0);
    for (std::size_t i = 0; i < chunks.size(); ++i)
        for (const auto& r : requests) hits[i] = saturatingAdd(hits[i], areaHit(chunks[i], r));
    return hits;
}

// Compressed adjacency: neighbours of chunk i are adjacency[offsets[i] .. offsets[i+1]), ascending, no duplicates.
struct LoadGraph {
    std::vector<std::uint32_t> mass;     // per chunk, 0..2^19
    std::vector<std::uint32_t> anchor;   // per chunk, 1 = anchored
    std::vector<std::uint32_t> offsets;  // n + 1
    std::vector<std::uint32_t> adjacency;
    std::vector<std::uint32_t> height;   // optional, per chunk: supports only from below (see the header)
    std::vector<std::array<std::int32_t, 6>> box;  // optional, per chunk: lo x y z, hi x y z (Q8), for bending
    std::uint32_t size() const { return static_cast<std::uint32_t>(mass.size()); }
};
struct LoadResult {
    std::vector<std::uint32_t> level, parent, load;
    std::uint32_t depth = 0;  // number of layers below the anchors
};

inline bool validLoadGraph(const LoadGraph& g) {
    const std::uint32_t n = g.size();
    if (n > kMaxLoadChunks || g.anchor.size() != n || g.offsets.size() != std::size_t(n) + 1 || g.offsets[0] != 0 ||
        g.offsets[n] != g.adjacency.size() || (!g.height.empty() && g.height.size() != n) ||
        (!g.box.empty() && g.box.size() != n))
        return false;
    for (const auto& b : g.box)
        for (int a = 0; a < 3; ++a)
            if (b[a] > b[a + 3] || b[a] < -kMaxQuantized || b[a + 3] > kMaxQuantized ||
                std::int64_t(b[a + 3]) - b[a] > kMaxBendingExtent)
                return false;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (g.mass[i] > kMaxChunkMass || g.offsets[i] > g.offsets[i + 1]) return false;
        for (std::uint32_t k = g.offsets[i]; k < g.offsets[i + 1]; ++k)
            if (g.adjacency[k] >= n || g.adjacency[k] == i || (k > g.offsets[i] && g.adjacency[k] <= g.adjacency[k - 1]))
                return false;
    }
    return true;
}

// Supports. Without heights (BFS layers): j supports i when j is one layer closer to an anchor. With heights
// (gravity): every supported neighbour strictly below i supports it, whatever its layer, and a chunk's level is the
// longest chain of supports down to an anchor, so all its supports have smaller levels (a stub of a cut column right
// under a slab carries its part even when the slab was also reached the short way through another column).
inline bool canSupport(const LoadGraph& g, std::uint32_t j, std::uint32_t i) {
    return g.height.empty() || g.height[j] < g.height[i];
}
inline bool supports(const LoadGraph& g, const LoadResult& r, std::uint32_t j, std::uint32_t i) {
    if (r.level[i] == kNone || r.level[i] == 0 || r.level[j] == kNone) return false;
    return g.height.empty() ? r.level[j] + 1 == r.level[i] : g.height[j] < g.height[i];
}
// Share of chunk i's load that support j carries (shared load); 0 when j is not one of its supports.
inline std::uint32_t loadShare(const LoadGraph& g, const LoadResult& r, std::uint32_t i, std::uint32_t j) {
    if (!supports(g, r, j, i)) return 0;
    std::uint32_t k = 0, first = kNone;
    for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e)
        if (supports(g, r, g.adjacency[e], i)) {
            if (!k) first = g.adjacency[e];
            ++k;
        }
    const std::uint32_t share = r.load[i] / k;
    return j == first ? r.load[i] - share * (k - 1) : share;
}
// Levels. Without heights: breadth-first layers from the anchors, parent = the lowest neighbour one layer closer.
// With heights: pass L gives level L+1 to every chunk that has a support at level L or above (the GPU pass reads
// L+1 too: those were raised in the same pass), so levels end as the longest support chains; parent = the lowest
// support. Passes stop when nothing changes.
inline LoadResult loadPathsReference(const LoadGraph& g, bool shared = false) {
    const std::uint32_t n = g.size();
    const bool directed = !g.height.empty();
    LoadResult r;
    r.level.assign(n, kNone);
    r.parent.assign(n, kNone);
    r.load = g.mass;
    for (std::uint32_t i = 0; i < n; ++i)
        if (g.anchor[i]) r.level[i] = 0;
    for (std::uint32_t pass = 0;; ++pass) {
        std::vector<std::uint32_t> raise;
        for (std::uint32_t i = 0; i < n; ++i) {
            if (g.anchor[i] || (!directed && r.level[i] != kNone) || (directed && r.level[i] != kNone && r.level[i] > pass))
                continue;
            for (std::uint32_t k = g.offsets[i]; k < g.offsets[i + 1]; ++k) {
                const std::uint32_t j = g.adjacency[k];
                if (r.level[j] == pass && canSupport(g, j, i)) {
                    if (!directed) r.parent[i] = j;  // ascending: the first match is the lowest
                    raise.push_back(i);
                    break;
                }
            }
        }
        for (const std::uint32_t i : raise) r.level[i] = pass + 1;
        if (raise.empty()) break;
        r.depth = pass + 1;
    }
    if (directed)
        for (std::uint32_t i = 0; i < n; ++i)
            for (std::uint32_t k = g.offsets[i]; k < g.offsets[i + 1] && r.parent[i] == kNone; ++k)
                if (supports(g, r, g.adjacency[k], i)) r.parent[i] = g.adjacency[k];
    for (std::uint32_t level = r.depth; level >= 1; --level)
        for (std::uint32_t i = 0; i < n; ++i) {
            if (r.level[i] != level) continue;
            if (!shared) {
                r.load[r.parent[i]] += r.load[i];
                continue;
            }
            std::uint32_t k = 0;
            for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e) k += supports(g, r, g.adjacency[e], i);
            const std::uint32_t share = r.load[i] / k, rest = r.load[i] - share * k;
            bool first = true;
            for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e)
                if (supports(g, r, g.adjacency[e], i)) {
                    r.load[g.adjacency[e]] += share + (first ? rest : 0);
                    first = false;
                }
        }
    return r;
}

// The contact patch of boxes a and b in plan (x, z): the overlap of their spans, clamped to a, in coordinates
// doubled and relative to the centre of a (so they stay within twice the extent cap). Touching boxes give a patch of
// zero width (a wall face). Out: lo x, lo z, hi x, hi z.
inline std::array<std::int64_t, 4> patch2(const std::array<std::int32_t, 6>& a, const std::array<std::int32_t, 6>& b) {
    std::array<std::int64_t, 4> out{};
    for (int k = 0; k < 2; ++k) {
        const int axis = k * 2;
        const std::int64_t c = std::int64_t(a[axis]) + a[axis + 3];
        const std::int64_t lo = std::clamp(std::max(a[axis], b[axis]), a[axis], a[axis + 3]);
        const std::int64_t hi = std::clamp(std::min(a[axis + 3], b[axis + 3]), a[axis], a[axis + 3]);
        out[std::size_t(k)] = 2 * std::min(lo, hi) - c, out[std::size_t(k) + 2] = 2 * std::max(lo, hi) - c;
    }
    return out;
}
// 16 plan directions, unit vectors * 4096 (rounded), for the distance of a point to the hull of the support patches:
// d = max over u of (u . C - max over corners p of u . p), at most 2 % short of the exact distance.
inline constexpr std::int32_t kBendDirs[16][2] = {{4096, 0}, {3784, 1567}, {2896, 2896}, {1567, 3784}, {0, 4096}, {-1567, 3784}, {-2896, 2896}, {-3784, 1567}, {-4096, 0}, {-3784, -1567}, {-2896, -2896}, {-1567, -3784}, {0, -4096}, {1567, -3784}, {2896, -2896}, {3784, -1567}};
// Bending stress per support bond of every chunk (see the header), 0 without boxes, for unsupported or anchored
// chunks and when the load centre lies over the supports. Integer only: doubled offsets |d| < 2^17, loads < 2^31,
// 64-bit products; the result saturates at 2^31 - 1.
inline std::vector<std::uint32_t> bendingStress(const LoadGraph& g, const LoadResult& r) {
    const std::uint32_t n = g.size();
    std::vector<std::uint32_t> out(n, 0);
    if (g.box.size() != n) return out;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (r.level[i] == kNone || r.level[i] == 0 || !r.load[i]) continue;
        const auto& bi = g.box[i];
        // Load centre: own mass at the centre (0), each share of a chunk resting on i at the middle of its patch.
        std::int64_t cx = 0, cz = 0;
        std::array<std::int64_t, 16> reach;  // max over support corners of u . p, per direction
        reach.fill(INT64_MIN);
        std::uint32_t k = 0;
        for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e) {
            const std::uint32_t j = g.adjacency[e];
            const auto p = patch2(bi, g.box[j]);
            if (supports(g, r, j, i)) {
                ++k;
                for (int u = 0; u < 16; ++u)
                    for (int c = 0; c < 4; ++c) {
                        const std::int64_t x = p[std::size_t(c & 1 ? 2 : 0)], z = p[std::size_t(c & 2 ? 3 : 1)];
                        reach[std::size_t(u)] = std::max(reach[std::size_t(u)], x * kBendDirs[u][0] + z * kBendDirs[u][1]);
                    }
            } else if (supports(g, r, i, j)) {
                const std::int64_t share = loadShare(g, r, j, i);
                cx += share * ((p[0] + p[2]) >> 1), cz += share * ((p[1] + p[3]) >> 1);  // floor halves (GPU: arithmetic shift)
            }
        }
        if (!k) continue;
        const std::int64_t L = r.load[i];
        const std::int64_t x = cx / L, z = cz / L;  // doubled, relative to the centre
        std::int64_t d = 0;                         // doubled * 4096
        for (int u = 0; u < 16; ++u) d = std::max(d, x * kBendDirs[u][0] + z * kBendDirs[u][1] - reach[std::size_t(u)]);
        if (!d) continue;
        // M = L * d; stress = M / (k * h): d and h both doubled, d also * 4096.
        const std::int64_t h2 = 2 * std::max<std::int64_t>(1, std::int64_t(bi[4]) - bi[1]);
        const std::uint64_t m = std::uint64_t(L) * std::uint64_t(d / 4096);
        out[i] = std::uint32_t(std::min<std::uint64_t>(m / std::uint64_t(std::int64_t(k) * h2), 0x7fffffffu));
    }
    return out;
}

}  // namespace aiverse::destruction
