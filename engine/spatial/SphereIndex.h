#pragma once
#include "CubeSphere.h"
#include "engine/core/FixedMath.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <queue>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Points on a sphere (SPATIUM stage 48): unit directions in Q16 raw units (Fixed raw, |v| = 65536), bucketed by
// the cells of a CubeSphere. Distances are exact integer squared chords |p - q|^2 in raw units, so results are
// identical on every platform and on the GPU (GpuSphereIndex.h):
//  - cap(q, chord):    every point with |p - q| <= chord (a spherical cap around q), ascending ids. Cells are
//                      visited by a flood over neighbors8 from q's cell while their bounding sphere meets the
//                      query ball; the cap is connected, so no cell holding a hit is missed.
//  - nearest(q, k):    the k points with the smallest (|p - q|^2, id), by growing caps.
// Chord for an angle: sphereChordForTurns (2 sin(angle / 2), rounded up, never below the true chord).
// Directions need not be exactly unit length (Fixed normalisation error is fine): every cell's bounding radius
// carries a margin. Ids are uint32, unique.
struct SpherePoint { uint32_t id = 0; std::array<int32_t, 3> dir{}; };
struct SphereCellBound { std::array<int32_t, 3> centre{}; int32_t radius = 0; };

inline int64_t sphereChordSquared(const std::array<int32_t, 3>& a, const std::array<int32_t, 3>& b) {
    int64_t s = 0;
    for (int i = 0; i < 3; ++i) { const int64_t d = int64_t(a[size_t(i)]) - b[size_t(i)]; s += d * d; }
    return s;
}
inline int64_t sphereIsqrt(int64_t v) {          // floor(sqrt(v)), v >= 0
    if (v <= 0) return 0;
    int64_t r = 0, bit = int64_t(1) << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1;
        bit >>= 2;
    }
    return r;
}
// Chord (raw units) of the arc `turns` (0..0.5) on the unit sphere, never below the true chord (half angle
// rounded up, sine error bound + 1).
inline int64_t sphereChordForTurns(Fixed turns) {
    const Fixed t = fxClamp(turns, Fixed{}, Fixed::fromRatio(1, 2));
    const Fixed half = Fixed::fromRaw((t.raw + 1) / 2);   // rounded up; sin is increasing on [0, 1/4]
    return 2 * (int64_t(fxSinTurns(half).raw) + 3);
}
inline std::array<int32_t, 3> sphereRaw(Vec3 v) { return {int32_t(v.x.raw), int32_t(v.y.raw), int32_t(v.z.raw)}; }

class SphereIndex {
    CubeSphere cs_;
    std::vector<SphereCellBound> bounds_;
    std::vector<uint32_t> first_;               // per cell: first point, cellCount + 1 entries
    std::vector<SpherePoint> points_;           // sorted by (cell, id)
    static Vec3 vec(const std::array<int32_t, 3>& d) { return {Fixed::fromRaw(d[0]), Fixed::fromRaw(d[1]), Fixed::fromRaw(d[2])}; }
    bool meets(int cell, const std::array<int32_t, 3>& q, int64_t chord) const {
        const auto& b = bounds_[size_t(cell)];
        const int64_t r = int64_t(b.radius) + chord;
        return sphereChordSquared(b.centre, q) <= r * r;
    }
public:
    static constexpr int32_t kMargin = 16;      // raw units on top of the exact corner radius
    explicit SphereIndex(int faceSize = 8) : cs_(faceSize) {
        bounds_.resize(size_t(cs_.cellCount()));
        const int n = cs_.faceSize();
        for (int id = 0; id < cs_.cellCount(); ++id) {
            const SphereCell c = cs_.cell(id);
            SphereCellBound b;b.centre = sphereRaw(cs_.cellCenterDir(id));
            int64_t worst = 0;
            for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i)
                worst = std::max(worst, sphereChordSquared(b.centre, sphereRaw(cs_.cornerDir(c.face, c.x + i, c.y + j))));
            b.radius = int32_t(sphereIsqrt(worst) + 1 + kMargin);
            (void)n;
            bounds_[size_t(id)] = b;
        }
        first_.assign(size_t(cs_.cellCount()) + 1, 0);
    }
    const CubeSphere& cubeSphere() const { return cs_; }
    const std::vector<SphereCellBound>& cellBounds() const { return bounds_; }
    const std::vector<uint32_t>& cellFirst() const { return first_; }
    const std::vector<SpherePoint>& points() const { return points_; }
    std::size_t size() const { return points_.size(); }

    void build(std::vector<SpherePoint> pts) {
        std::vector<std::pair<int, std::size_t>> key(pts.size());
        for (std::size_t i = 0; i < pts.size(); ++i) {
            for (int a = 0; a < 3; ++a)
                if (pts[i].dir[size_t(a)] < -(int32_t(1) << 20) || pts[i].dir[size_t(a)] > (int32_t(1) << 20))
                    throw std::invalid_argument("sphere point direction out of range");
            key[i] = {cs_.cellFromDir(vec(pts[i].dir)), i};
        }
        std::sort(key.begin(), key.end(), [&](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : pts[a.second].id < pts[b.second].id;
        });
        points_.clear();points_.reserve(pts.size());
        first_.assign(size_t(cs_.cellCount()) + 1, 0);
        for (const auto& [cell, i] : key) { points_.push_back(pts[i]); ++first_[size_t(cell) + 1]; }
        for (std::size_t c = 1; c < first_.size(); ++c) first_[c] += first_[c - 1];
        for (std::size_t i = 1; i < points_.size(); ++i)
            if (points_[i - 1].id == points_[i].id && key[i - 1].first == key[i].first) throw std::invalid_argument("duplicate sphere point id");
    }
    // (squared chord, id) of every point within `chord` of q, unordered.
    void capDistances(const std::array<int32_t, 3>& q, int64_t chord, std::vector<std::pair<int64_t, uint32_t>>& out) const {
        out.clear();
        if (chord < 0 || points_.empty() || (q[0] == 0 && q[1] == 0 && q[2] == 0)) return;
        const int64_t c2 = chord * chord;
        std::vector<uint8_t> seen(size_t(cs_.cellCount()), 0);
        std::vector<int> stack{cs_.cellFromDir(vec(q))};
        seen[size_t(stack[0])] = 1;
        while (!stack.empty()) {
            const int cell = stack.back();stack.pop_back();
            if (!meets(cell, q, chord)) continue;
            for (uint32_t j = first_[size_t(cell)]; j < first_[size_t(cell) + 1]; ++j) {
                const int64_t d = sphereChordSquared(points_[j].dir, q);
                if (d <= c2) out.push_back({d, points_[j].id});
            }
            int nb[8];const int n = cs_.neighbors8(cell, nb);
            for (int k = 0; k < n; ++k) if (!seen[size_t(nb[k])]) { seen[size_t(nb[k])] = 1; stack.push_back(nb[k]); }
        }
    }
    void cap(const std::array<int32_t, 3>& q, int64_t chord, std::vector<uint32_t>& out) const {
        std::vector<std::pair<int64_t, uint32_t>> hits;capDistances(q, chord, hits);
        out.clear();out.reserve(hits.size());
        for (const auto& h : hits) out.push_back(h.second);
        std::sort(out.begin(), out.end());
    }
    // (squared chord, id) of the k nearest points, ascending.
    void nearest(const std::array<int32_t, 3>& q, std::size_t k, std::vector<std::pair<int64_t, uint32_t>>& out) const {
        out.clear();
        if (!k || points_.empty() || (q[0] == 0 && q[1] == 0 && q[2] == 0)) return;
        k = std::min(k, points_.size());
        int64_t chord = std::max<int64_t>(1, bounds_[0].radius);
        while (true) {
            capDistances(q, chord, out);
            if (out.size() >= k || chord > 4 * 65536) break;
            chord *= 2;
        }
        std::sort(out.begin(), out.end());
        if (out.size() > k) out.resize(k);
    }
};

} // namespace aiverse::spatial
