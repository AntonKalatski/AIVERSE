#pragma once
#include "CubeSphere.h"
#include "ExactIntegerMetric.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Spherical cell topologies (SPATIUM stage 49): one interface for cell grids on a sphere, so searches, fields
// and queries work on any of them. Two implementations:
//  - CubeSphereTopology: the engine default (CubeSphere: six warped N x N faces, 8 neighbours, 7 at the eight
//    cube-corner cells). World, rendering and editors use it.
//  - GeodesicSphere: icosahedral geodesic grid (frequency n: 10 n^2 + 2 cells, hexagons and twelve pentagons,
//    6 / 5 neighbours at nearly equal distances), for projects that want isotropic steps over a regular N x N grid.
// All values are integer and identical on every platform:
//  - directions: Q16 raw unit vectors (Fixed raw), centres exactly as the topology defines them;
//  - cellFromDir: GeodesicSphere picks the centre with the largest dot product (ties: lowest id); CubeSphere keeps
//    its own face / warp-table rule;
//  - cellArea: Q32 steradians (raw / 2^32), from the planar areas of the cell's triangles (dual triangles split
//    in three for the geodesic grid, the quad's two triangles for the cube-sphere), summing to slightly under 4 pi
//    (planar triangles; 0.995 of 4 pi at frequency 8, coarser grids less);
//  - stepChord: chord between two cell centres in Q16 raw units (floor of the exact length).
// bakeSphereSteps turns a topology into a CSR step table (neighbours in the topology's order, cost = chord), the
// form NAV cell searches and their GPU twins read.
class SphereCellTopology {
public:
    virtual ~SphereCellTopology() = default;
    virtual int cellCount() const = 0;
    virtual int maxNeighbors() const = 0;
    virtual int cellFromDir(Vec3 dir) const = 0;
    virtual std::array<int32_t, 3> cellCentre(int cell) const = 0;     // Q16 raw
    virtual int neighbors(int cell, int out[8]) const = 0;             // returns the count
    virtual int64_t cellArea(int cell) const = 0;                      // Q32 steradians
    int64_t stepChord(int a, int b) const;
};

inline uint64_t sphereIsqrtU128(ExactU128 v) {   // floor(sqrt(v))
    if (v.high == 0 && v.low < (uint64_t(1) << 52)) {
        // Fast path: a double estimate, then exact integer correction, so the result is the same on every platform.
        uint64_t r = uint64_t(std::sqrt(double(v.low)));
        while (r * r > v.low) --r;
        while ((r + 1) * (r + 1) <= v.low) ++r;
        return r;
    }
    uint64_t r = 0;
    for (int bit = 63; bit >= 0; --bit) {
        const uint64_t c = r | (uint64_t(1) << bit);
        if (exactMul64(c, c) <= v) r = c;
    }
    return r;
}
inline uint64_t sphereLength(int64_t x, int64_t y, int64_t z) {       // floor(|(x, y, z)|), |components| < 2^62
    auto sq = [](int64_t a) { const uint64_t m = a < 0 ? uint64_t(-(a + 1)) + 1 : uint64_t(a); return exactMul64(m, m); };
    return sphereIsqrtU128(exactAdd(exactAdd(sq(x), sq(y)), sq(z)));
}
// floor of the exact chord between two Q16 centres
inline int64_t sphereCentreChord(const std::array<int32_t, 3>& p, const std::array<int32_t, 3>& q) {
    return int64_t(sphereLength(int64_t(p[0]) - q[0], int64_t(p[1]) - q[1], int64_t(p[2]) - q[2]));
}
inline int64_t SphereCellTopology::stepChord(int a, int b) const { return sphereCentreChord(cellCentre(a), cellCentre(b)); }
// Twice the planar area of triangle (a, b, c) of Q16 points, in Q32 units.
inline uint64_t sphereTriangleArea2(const std::array<int32_t, 3>& a, const std::array<int32_t, 3>& b, const std::array<int32_t, 3>& c) {
    const int64_t ux = int64_t(b[0]) - a[0], uy = int64_t(b[1]) - a[1], uz = int64_t(b[2]) - a[2];
    const int64_t vx = int64_t(c[0]) - a[0], vy = int64_t(c[1]) - a[1], vz = int64_t(c[2]) - a[2];
    return sphereLength(uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx);
}

class CubeSphereTopology final : public SphereCellTopology {
    CubeSphere cs_;
    std::vector<int64_t> area_;
public:
    explicit CubeSphereTopology(int faceSize = 16) : cs_(faceSize) {
        area_.resize(size_t(cs_.cellCount()));
        for (int id = 0; id < cs_.cellCount(); ++id) {
            const SphereCell c = cs_.cell(id);
            auto corner = [&](int i, int j) {
                const Vec3 d = cs_.cornerDir(c.face, c.x + i, c.y + j);
                return std::array<int32_t, 3>{int32_t(q16(d.x)), int32_t(q16(d.y)), int32_t(q16(d.z))};
            };
            const auto p00 = corner(0, 0), p10 = corner(1, 0), p11 = corner(1, 1), p01 = corner(0, 1);
            area_[size_t(id)] = int64_t((sphereTriangleArea2(p00, p10, p11) + sphereTriangleArea2(p00, p11, p01)) / 2);
        }
    }
    const CubeSphere& cubeSphere() const { return cs_; }
    int cellCount() const override { return cs_.cellCount(); }
    int maxNeighbors() const override { return 8; }
    int cellFromDir(Vec3 dir) const override { return cs_.cellFromDir(dir); }
    std::array<int32_t, 3> cellCentre(int cell) const override {
        const Vec3 d = cs_.cellCenterDir(cell);
        return {int32_t(q16(d.x)), int32_t(q16(d.y)), int32_t(q16(d.z))};
    }
    int neighbors(int cell, int out[8]) const override { return cs_.neighbors8(cell, out); }
    int64_t cellArea(int cell) const override { return area_[size_t(cell)]; }
};

// Icosahedral geodesic grid. Cells are the vertices of the icosahedron subdivided at frequency n (lattice points
// i A + j B + k C, i + j + k = n, of every face, exact integers, shared points merged), projected to the sphere.
// cellFromDir: the face whose centroid is closest (largest dot, lowest face), then a greedy walk from that face's
// middle vertex to the neighbour with the largest dot until none is larger (ties: lowest id). Directions are
// shifted right until every component is below 2^24, so dots are exact in int64 (GPU twin: GpuGeodesicSphere.h).
// The walk takes at most walkLimit(cellCount) steps (about 0.67 n are needed, the limit is about 1.6 n + 16), so the
// GPU twin runs loops with fixed bounds.
class GeodesicSphere final : public SphereCellTopology {
public:
    static constexpr int kMaxFrequency = 2048;
    static constexpr int64_t kScale = 65536, kPhi = 106040;   // icosahedron vertex coordinates 0, 1, phi (Q16)
private:
    int n_;
    std::vector<std::array<int32_t, 3>> centre_;
    std::vector<uint32_t> first_, adj_;                        // neighbour CSR, ascending ids
    std::vector<int64_t> area_;
    std::array<std::array<int32_t, 3>, 20> faceCentre_{};
    std::array<uint32_t, 20> faceStart_{};
    static int64_t dot(const std::array<int32_t, 3>& a, const std::array<int64_t, 3>& d) {
        return int64_t(a[0]) * d[0] + int64_t(a[1]) * d[1] + int64_t(a[2]) * d[2];
    }
    static std::array<int32_t, 3> unit(int64_t x, int64_t y, int64_t z) {
        const int64_t len = int64_t(sphereLength(x, y, z));
        auto q = [&](int64_t v) {                                   // round half away from zero
            const int64_t num = v * kScale * 2;
            return int32_t(num >= 0 ? (num + len) / (2 * len) : -((-num + len) / (2 * len)));
        };
        return {q(x), q(y), q(z)};
    }
public:
    explicit GeodesicSphere(int frequency = 8) : n_(std::clamp(frequency, 1, kMaxFrequency)) {
        std::array<std::array<int64_t, 3>, 12> v{};
        int k = 0;
        for (int s1 : {-1, 1}) for (int s2 : {-1, 1}) {
            v[size_t(k++)] = {0, s1 * kScale, s2 * kPhi};
            v[size_t(k++)] = {s1 * kScale, s2 * kPhi, 0};
            v[size_t(k++)] = {s2 * kPhi, 0, s1 * kScale};
        }
        auto d2 = [&](int a, int b) {
            int64_t s = 0;for (int i = 0; i < 3; ++i) { const int64_t d = v[size_t(a)][size_t(i)] - v[size_t(b)][size_t(i)]; s += d * d; }
            return s;
        };
        const int64_t edge2 = 4 * kScale * kScale, limit = edge2 + edge2 / 2;
        std::vector<std::array<int, 3>> faces;
        for (int a = 0; a < 12; ++a) for (int b = a + 1; b < 12; ++b) for (int c = b + 1; c < 12; ++c)
            if (d2(a, b) < limit && d2(b, c) < limit && d2(a, c) < limit) faces.push_back({a, b, c});
        if (faces.size() != 20) throw std::logic_error("icosahedron construction");
        std::map<std::array<int64_t, 3>, uint32_t> ids;
        std::vector<std::array<int64_t, 3>> lattice;
        std::vector<std::array<uint32_t, 3>> tris;
        auto vertex = [&](const std::array<int, 3>& f, int i, int j) {
            const int kk = n_ - i - j;
            std::array<int64_t, 3> p{};
            for (int a = 0; a < 3; ++a)
                p[size_t(a)] = v[size_t(f[0])][size_t(a)] * kk + v[size_t(f[1])][size_t(a)] * i + v[size_t(f[2])][size_t(a)] * j;
            auto [it, fresh] = ids.emplace(p, uint32_t(lattice.size()));
            if (fresh) lattice.push_back(p);
            return it->second;
        };
        for (std::size_t fi = 0; fi < faces.size(); ++fi) {
            const auto& f = faces[fi];
            for (int j = 0; j <= n_; ++j) for (int i = 0; i + j <= n_; ++i) {
                const uint32_t a = vertex(f, i, j);
                if (i + j < n_) {
                    tris.push_back({a, vertex(f, i + 1, j), vertex(f, i, j + 1)});
                    if (i + j + 1 < n_) tris.push_back({vertex(f, i + 1, j), vertex(f, i + 1, j + 1), vertex(f, i, j + 1)});
                }
            }
            int64_t cx = 0, cy = 0, cz = 0;
            for (int a : f) { cx += v[size_t(a)][0]; cy += v[size_t(a)][1]; cz += v[size_t(a)][2]; }
            faceCentre_[fi] = unit(cx, cy, cz);
            faceStart_[fi] = vertex(f, n_ / 3, n_ / 3);
        }
        centre_.resize(lattice.size());
        for (std::size_t i = 0; i < lattice.size(); ++i) centre_[i] = unit(lattice[i][0], lattice[i][1], lattice[i][2]);
        std::vector<std::vector<uint32_t>> nb(lattice.size());
        area_.assign(lattice.size(), 0);
        std::vector<uint64_t> area2(lattice.size(), 0);
        for (const auto& t : tris) {
            for (int e = 0; e < 3; ++e) { nb[t[size_t(e)]].push_back(t[size_t((e + 1) % 3)]); nb[t[size_t((e + 1) % 3)]].push_back(t[size_t(e)]); }
            const uint64_t a2 = sphereTriangleArea2(centre_[t[0]], centre_[t[1]], centre_[t[2]]);
            for (uint32_t c : t) area2[c] += a2;
        }
        first_.assign(lattice.size() + 1, 0);
        for (std::size_t i = 0; i < nb.size(); ++i) {
            auto& l = nb[i];std::sort(l.begin(), l.end());l.erase(std::unique(l.begin(), l.end()), l.end());
            first_[i + 1] = first_[i] + uint32_t(l.size());
            adj_.insert(adj_.end(), l.begin(), l.end());
            area_[i] = int64_t(area2[i] / 6);   // a third of each incident triangle (area2 is twice the area)
        }
    }
    int frequency() const { return n_; }
    int cellCount() const override { return int(centre_.size()); }
    int maxNeighbors() const override { return 6; }
    std::array<int32_t, 3> cellCentre(int cell) const override { return centre_[size_t(cell)]; }
    int neighbors(int cell, int out[8]) const override {
        int c = 0;for (uint32_t j = first_[size_t(cell)]; j < first_[size_t(cell) + 1]; ++j) out[c++] = int(adj_[j]);
        return c;
    }
    int64_t cellArea(int cell) const override { return area_[size_t(cell)]; }
    // Direction reduced so every component is below 2^24 (exact dots); the GPU twin does the same.
    static std::array<int64_t, 3> reduceDir(Vec3 d) {
        std::array<int64_t, 3> r{q16(d.x), q16(d.y), q16(d.z)};
        auto big = [&] { for (auto x : r) if (x >= (int64_t(1) << 24) || x <= -(int64_t(1) << 24)) return true; return false; };
        while (big()) for (auto& x : r) x >>= 1;                   // arithmetic shift (floor), as on the GPU
        return r;
    }
    // isqrt(cells) / 2 + 16, the same integer formula on the GPU
    static uint32_t walkLimit(uint32_t cells) {
        uint32_t r = uint32_t(std::sqrt(double(cells)));
        while (uint64_t(r) * r > cells) --r;
        while (uint64_t(r + 1) * (r + 1) <= cells) ++r;
        return r / 2 + 16;
    }
    int cellFromDir(Vec3 dir) const override {
        const auto d = reduceDir(dir);
        int face = 0;int64_t best = dot(faceCentre_[0], d);
        for (int f = 1; f < 20; ++f) { const int64_t s = dot(faceCentre_[size_t(f)], d); if (s > best) { best = s; face = f; } }
        uint32_t cur = faceStart_[size_t(face)];
        int64_t cd = dot(centre_[cur], d);
        for (uint32_t step = 0, limit = walkLimit(uint32_t(centre_.size())); step < limit; ++step) {
            uint32_t next = cur;int64_t nd = cd;
            for (uint32_t j = first_[cur]; j < first_[cur + 1]; ++j) {
                const uint32_t u = adj_[j];const int64_t s = dot(centre_[u], d);
                if (s > nd || (s == nd && u < next)) { next = u; nd = s; }
            }
            if (next == cur) break;
            cur = next;cd = nd;
        }
        return int(cur);
    }
    const std::vector<std::array<int32_t, 3>>& centres() const { return centre_; }
    const std::vector<uint32_t>& neighbourFirst() const { return first_; }
    const std::vector<uint32_t>& neighbourList() const { return adj_; }
    const std::array<std::array<int32_t, 3>, 20>& faceCentres() const { return faceCentre_; }
    const std::array<uint32_t, 20>& faceStarts() const { return faceStart_; }
};

struct SphereSteps {
    std::vector<uint32_t> first;   // cellCount + 1
    std::vector<uint32_t> to;
    std::vector<uint32_t> cost;    // chord, Q16 raw
};
// Centres are computed once per cell (cellCentre can be costly, e.g. the cube-sphere's warped direction), so the
// table equals stepChord for every step at a fraction of the cost.
inline SphereSteps bakeSphereSteps(const SphereCellTopology& t) {
    const int cells = t.cellCount();
    std::vector<std::array<int32_t, 3>> centre(static_cast<size_t>(cells));
    for (int c = 0; c < cells; ++c) centre[size_t(c)] = t.cellCentre(c);
    SphereSteps s;
    s.first.reserve(size_t(cells) + 1);s.to.reserve(size_t(cells) * size_t(t.maxNeighbors()));s.cost.reserve(s.to.capacity());
    s.first.push_back(0);
    for (int c = 0; c < cells; ++c) {
        int nb[8];const int n = t.neighbors(c, nb);
        for (int k = 0; k < n; ++k) {
            s.to.push_back(uint32_t(nb[k]));
            s.cost.push_back(uint32_t(sphereCentreChord(centre[size_t(c)], centre[size_t(nb[k])])));
        }
        s.first.push_back(uint32_t(s.to.size()));
    }
    return s;
}

} // namespace aiverse::spatial
