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
#pragma once
#include <algorithm>
#include <array>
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
    std::uint32_t size() const { return static_cast<std::uint32_t>(mass.size()); }
};
struct LoadResult {
    std::vector<std::uint32_t> level, parent, load;
    std::uint32_t depth = 0;  // number of layers below the anchors
};

inline bool validLoadGraph(const LoadGraph& g) {
    const std::uint32_t n = g.size();
    if (n > kMaxLoadChunks || g.anchor.size() != n || g.offsets.size() != std::size_t(n) + 1 || g.offsets[0] != 0 ||
        g.offsets[n] != g.adjacency.size() || (!g.height.empty() && g.height.size() != n))
        return false;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (g.mass[i] > kMaxChunkMass || g.offsets[i] > g.offsets[i + 1]) return false;
        for (std::uint32_t k = g.offsets[i]; k < g.offsets[i + 1]; ++k)
            if (g.adjacency[k] >= n || g.adjacency[k] == i || (k > g.offsets[i] && g.adjacency[k] <= g.adjacency[k - 1]))
                return false;
    }
    return true;
}

// The layer-by-layer rule the GPU passes follow: in pass L every chunk without a level that has a neighbour at
// level L takes level L+1 and the lowest such neighbour as parent.
inline bool canSupport(const LoadGraph& g, std::uint32_t j, std::uint32_t i) {
    return g.height.empty() || g.height[j] <= g.height[i];
}
// Share of chunk i's load that support j carries (shared load); 0 when j is not one of its supports.
inline std::uint32_t loadShare(const LoadGraph& g, const LoadResult& r, std::uint32_t i, std::uint32_t j) {
    if (r.level[i] == kNone || r.level[i] == 0 || r.level[j] + 1 != r.level[i]) return 0;
    std::uint32_t k = 0, first = kNone;
    bool support = false;
    for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e)
        if (r.level[g.adjacency[e]] + 1 == r.level[i] && canSupport(g, g.adjacency[e], i)) {
            if (!k) first = g.adjacency[e];
            support = support || g.adjacency[e] == j;
            ++k;
        }
    if (!support) return 0;
    const std::uint32_t share = r.load[i] / k;
    return j == first ? r.load[i] - share * (k - 1) : share;
}
inline LoadResult loadPathsReference(const LoadGraph& g, bool shared = false) {
    const std::uint32_t n = g.size();
    LoadResult r;
    r.level.assign(n, kNone);
    r.parent.assign(n, kNone);
    r.load = g.mass;
    for (std::uint32_t i = 0; i < n; ++i)
        if (g.anchor[i]) r.level[i] = 0;
    for (std::uint32_t pass = 0;; ++pass) {
        bool changed = false;
        for (std::uint32_t i = 0; i < n; ++i) {
            if (r.level[i] != kNone) continue;
            for (std::uint32_t k = g.offsets[i]; k < g.offsets[i + 1]; ++k)
                if (r.level[g.adjacency[k]] == pass && canSupport(g, g.adjacency[k], i)) {
                    r.parent[i] = g.adjacency[k];  // ascending: the first match is the lowest
                    break;
                }
        }
        for (std::uint32_t i = 0; i < n; ++i)
            if (r.level[i] == kNone && r.parent[i] != kNone) {
                r.level[i] = pass + 1;
                changed = true;
            }
        if (!changed) break;
        r.depth = pass + 1;
    }
    for (std::uint32_t level = r.depth; level >= 1; --level)
        for (std::uint32_t i = 0; i < n; ++i) {
            if (r.level[i] != level) continue;
            if (!shared) {
                r.load[r.parent[i]] += r.load[i];
                continue;
            }
            std::uint32_t k = 0;
            for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e)
                k += r.level[g.adjacency[e]] + 1 == level && canSupport(g, g.adjacency[e], i);
            const std::uint32_t share = r.load[i] / k, rest = r.load[i] - share * k;
            bool first = true;
            for (std::uint32_t e = g.offsets[i]; e < g.offsets[i + 1]; ++e)
                if (r.level[g.adjacency[e]] + 1 == level && canSupport(g, g.adjacency[e], i)) {
                    r.load[g.adjacency[e]] += share + (first ? rest : 0);
                    first = false;
                }
        }
    return r;
}

}  // namespace aiverse::destruction
