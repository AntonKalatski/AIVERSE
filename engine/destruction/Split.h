// SHATTER D5: runtime Voronoi split of a chunk, CPU reference of the GPU twin in engine/destruction/GpuDestructionSplit.h.
//
// When a chunk without authored children breaks, SHATTER can split it into Voronoi cells around sites derived from the
// break event key (no RNG state, same pieces on every machine). The chunk box is sampled on a G x G x G grid (G 2..32);
// each sample takes the nearest site (lowest index on ties). Per cell: sample count (volume share), the sample-index
// bounding box (the piece box), whether it touches the bottom face, and the number of sample faces it shares with every
// other cell (bond contact area). Pure 32-bit integer arithmetic, so the GPU result is bit-identical to this reference
// in both numeric modes (catalog check BitExact).
//
// Units. Grid space: G * 32 units per axis; sample (i, j, k) sits at 32 * i + 16. Sites are in grid units
// (0 .. G * 32 - 1). Distances are anisotropic: per axis delta * weight / 16 with weight = 256 * extent / max extent
// (1..256), so |term| <= 2^14 and the squared sum stays below 2^30.
// The exact polyhedral cell surfaces (interior faces, caps, UV) are presentation, built in D6 from the same sites.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace aiverse::destruction {

inline constexpr std::uint32_t kMinSplitGrid = 2, kMaxSplitGrid = 32;
inline constexpr std::uint32_t kMinSplitSites = 2, kMaxSplitSites = 32;
inline constexpr std::uint32_t kSplitCellWords = 8;  // count, lo i/j/k, hi i/j/k, bottom

struct SplitInput {
    std::uint32_t grid = 8;
    std::array<std::int32_t, 3> weight{256, 256, 256};
    std::vector<std::array<std::int32_t, 4>> sites;  // x, y, z in grid units, w = 0
};
struct SplitResult {
    std::vector<std::uint32_t> labels;    // grid^3, x fastest
    std::vector<std::uint32_t> cells;     // kSplitCellWords per site; lo = 0xffffffff when the cell is empty
    std::vector<std::uint32_t> contacts;  // sites^2; [a * S + b] for a < b: shared sample faces
};

inline bool validSplitInput(const SplitInput& in) {
    if (in.grid < kMinSplitGrid || in.grid > kMaxSplitGrid || in.sites.size() < kMinSplitSites ||
        in.sites.size() > kMaxSplitSites)
        return false;
    for (auto w : in.weight)
        if (w < 1 || w > 256) return false;
    const std::int32_t span = static_cast<std::int32_t>(in.grid * 32);
    for (const auto& s : in.sites)
        if (s[0] < 0 || s[0] >= span || s[1] < 0 || s[1] >= span || s[2] < 0 || s[2] >= span || s[3] != 0) return false;
    return true;
}

inline std::uint32_t splitNearest(const SplitInput& in, std::uint32_t i, std::uint32_t j, std::uint32_t k) {
    const std::int32_t p[3] = {static_cast<std::int32_t>(32 * i + 16), static_cast<std::int32_t>(32 * j + 16),
                               static_cast<std::int32_t>(32 * k + 16)};
    std::uint32_t best = 0, bestD = 0xffffffffu;
    for (std::uint32_t s = 0; s < in.sites.size(); ++s) {
        std::uint32_t d = 0;
        for (int a = 0; a < 3; ++a) {
            const std::int32_t t = ((p[a] - in.sites[s][a]) * in.weight[a]) / 16;
            d += static_cast<std::uint32_t>(t * t);
        }
        if (d < bestD) {
            bestD = d;
            best = s;
        }
    }
    return best;
}

inline SplitResult splitReference(const SplitInput& in) {
    SplitResult r;
    const std::uint32_t g = in.grid, n = g * g * g, sc = static_cast<std::uint32_t>(in.sites.size());
    r.labels.resize(n);
    r.cells.assign(std::size_t(sc) * kSplitCellWords, 0);
    for (std::uint32_t s = 0; s < sc; ++s)
        for (int a = 1; a <= 3; ++a) r.cells[s * kSplitCellWords + a] = 0xffffffffu;
    r.contacts.assign(std::size_t(sc) * sc, 0);
    for (std::uint32_t k = 0; k < g; ++k)
        for (std::uint32_t j = 0; j < g; ++j)
            for (std::uint32_t i = 0; i < g; ++i) r.labels[(k * g + j) * g + i] = splitNearest(in, i, j, k);
    for (std::uint32_t k = 0; k < g; ++k)
        for (std::uint32_t j = 0; j < g; ++j)
            for (std::uint32_t i = 0; i < g; ++i) {
                const std::uint32_t l = r.labels[(k * g + j) * g + i];
                auto* c = &r.cells[l * kSplitCellWords];
                const std::uint32_t idx[3] = {i, j, k};
                c[0] += 1;
                for (int a = 0; a < 3; ++a) {
                    c[1 + a] = idx[a] < c[1 + a] ? idx[a] : c[1 + a];
                    c[4 + a] = idx[a] > c[4 + a] ? idx[a] : c[4 + a];
                }
                if (j == 0) c[7] = 1;
                if (i + 1 < g) {
                    const std::uint32_t o = r.labels[(k * g + j) * g + i + 1];
                    if (o != l) ++r.contacts[(l < o ? l : o) * sc + (l < o ? o : l)];
                }
                if (j + 1 < g) {
                    const std::uint32_t o = r.labels[(k * g + j + 1) * g + i];
                    if (o != l) ++r.contacts[(l < o ? l : o) * sc + (l < o ? o : l)];
                }
                if (k + 1 < g) {
                    const std::uint32_t o = r.labels[((k + 1) * g + j) * g + i];
                    if (o != l) ++r.contacts[(l < o ? l : o) * sc + (l < o ? o : l)];
                }
            }
    return r;
}

// Sites from an event key: SplitMix64 per site, uniform in grid space. Optional focus (grid units) pulls the first
// half of the sites into a ball of `focusRadius` grid units around it (denser cracks near the hit).
inline std::uint64_t splitMix(std::uint64_t& s) {
    std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}
inline std::vector<std::array<std::int32_t, 4>> splitSites(std::uint64_t key, std::uint32_t grid, std::uint32_t count,
                                                           const std::array<std::int32_t, 3>* focus = nullptr,
                                                           std::int32_t focusRadius = 0) {
    std::vector<std::array<std::int32_t, 4>> sites;
    const std::uint32_t span = grid * 32;
    std::uint64_t s = key;
    for (std::uint32_t n = 0; n < count; ++n) {
        std::array<std::int32_t, 4> p{};
        for (int a = 0; a < 3; ++a) {
            const std::uint32_t v = static_cast<std::uint32_t>(splitMix(s) >> 32);
            if (focus && focusRadius > 0 && n < count / 2) {
                const std::int32_t off = static_cast<std::int32_t>(v % static_cast<std::uint32_t>(2 * focusRadius + 1)) - focusRadius;
                const std::int32_t c = (*focus)[a] + off;
                p[a] = c < 0 ? 0 : c >= static_cast<std::int32_t>(span) ? static_cast<std::int32_t>(span) - 1 : c;
            } else {
                p[a] = static_cast<std::int32_t>(v % span);
            }
        }
        sites.push_back(p);
    }
    return sites;
}

}  // namespace aiverse::destruction
