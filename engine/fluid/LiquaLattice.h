#pragma once
// LIQUA D3Q19 in a closed, body-local box. One lattice interval per tick.
// The component owns post-collision populations. Pull streaming only reads the previous tick.
#include "engine/core/Fixed.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace aiverse::fluid {

using LatticeSize = std::array<uint32_t, 3>;
inline constexpr uint32_t kLatticeMaxCells = 131072;
inline constexpr uint32_t latticeCells(LatticeSize size) {
    uint32_t n = 1;
    for (uint32_t axis : size) {
        if (!axis || axis > kLatticeMaxCells / n) return 0;
        n *= axis;
    }
    return n;
}

// Opposite velocity is in column 3. Shared verbatim with the GPU uniform block.
inline constexpr std::array<std::array<int32_t, 4>, 19> kLatticeDirections{{
    {0,0,0,0}, {1,0,0,2}, {-1,0,0,1}, {0,1,0,4}, {0,-1,0,3}, {0,0,1,6}, {0,0,-1,5},
    {1,1,0,8}, {-1,-1,0,7}, {1,-1,0,10}, {-1,1,0,9},
    {1,0,1,12}, {-1,0,-1,11}, {1,0,-1,14}, {-1,0,1,13},
    {0,1,1,16}, {0,-1,-1,15}, {0,1,-1,18}, {0,-1,1,17}
}};
template<class S> using LatticeCell = std::array<S, 19>;

template<class S> struct BasicLiquaLattice {
    LatticeSize size{};
    S omega = S::fromInt(1);              // BGK relaxation rate, (0,1] without over-relaxation
    std::vector<uint32_t> solid;          // 1 = stationary no-slip obstacle
    std::vector<LatticeCell<S>> cells;    // x fastest
    std::vector<S> smoke;                 // optional passive scalar mass per cell
};
using LiquaLattice = BasicLiquaLattice<Real>;

template<class S> inline bool latticeShapeValid(const BasicLiquaLattice<S>& grid) {
    const uint32_t n = latticeCells(grid.size);
    return n && grid.omega > S{} && grid.omega <= S::fromInt(1) &&
           grid.cells.size() == n && grid.solid.size() == n && (grid.smoke.empty() || grid.smoke.size() == n);
}

template<class S> struct LatticeMoments {
    S density{};
    BasicVec3<S> momentum{};
    BasicVec3<S> velocity() const { return density > S{} ? momentum / density : BasicVec3<S>{}; }
};

template<class S> inline BasicVec3<S> latticeDirection(uint32_t q) {
    const auto& c = kLatticeDirections[q];
    return {S::fromInt(c[0]), S::fromInt(c[1]), S::fromInt(c[2])};
}

template<class S> inline LatticeMoments<S> latticeMoments(const LatticeCell<S>& f) {
    LatticeMoments<S> m;
    for (uint32_t q = 0; q < 19; ++q) {
        m.density += f[q];
        m.momentum += latticeDirection<S>(q) * f[q];
    }
    return m;
}

namespace lattice_detail {
// Isothermal equilibrium with c_s^2 = 1/3. Correct the rounding residual on
// axial populations then close the mass balance on the rest population.
template<class S> inline LatticeCell<S> collide(const LatticeCell<S>& f, LatticeMoments<S> m, S omega) {
    const auto u = m.velocity();
    const S base = S::fromInt(1) - S::fromRatio(3, 2) * u.dot(u);
    LatticeCell<S> result{};
    BasicVec3<S> sum{};
    S moving{};
    for (uint32_t q = 1; q < 19; ++q) {
        const auto c = latticeDirection<S>(q);
        const S cu = c.dot(u);
        const S factor = base + S::fromInt(3) * cu + S::fromRatio(9, 2) * (cu * cu);
        const S weight = q <= 6 ? S::fromRatio(1, 18) : S::fromRatio(1, 36);
        const S eq = (m.density * weight) * factor;
        const S pop = f[q] + omega * (eq - f[q]);
        if (pop < S{}) return f; // unstable local state: keep the streamed, nonnegative distribution
        result[q] = pop;
        moving += pop;
        sum += c * pop;
    }
    const auto error = m.momentum - sum;
    uint32_t axis = 1;
    for (S diff : {error.x, error.y, error.z}) {
        result[axis + (diff < S{} ? 1 : 0)] += fxAbs(diff);
        moving += fxAbs(diff);
        axis += 2;
    }
    if (moving > m.density) return f;
    result[0] = m.density - moving;
    return result;
}
} // namespace lattice_detail

// Lattice units. Normalized density near 1 and speed <= 0.1 cell/tick.
template<class S> inline bool latticeSeed(BasicLiquaLattice<S>& g, uint32_t i, S density, BasicVec3<S> u = {}) {
    const S vmax = S::fromRatio(1, 10);
    auto bounded = [vmax](S v) { return v >= -vmax && v <= vmax; };
    if (!latticeShapeValid(g) || i >= g.cells.size() || g.solid[i] ||
        !(density >= S::fromRatio(1, 2) && density <= S::fromRatio(3, 2)) ||
        !bounded(u.x) || !bounded(u.y) || !bounded(u.z) || u.dot(u) > vmax * vmax) return false;
    g.cells[i] = lattice_detail::collide<S>({}, {density, u * density}, S::fromInt(1));
    return true;
}

template<class S> inline bool latticeInit(BasicLiquaLattice<S>& grid, LatticeSize size,
                                        S omega = S::fromInt(1)) {
    const uint32_t n = latticeCells(size);
    if (!n || !(omega > S{} && omega <= S::fromInt(1))) return false;
    const auto rest = lattice_detail::collide<S>({}, {S::fromInt(1), {}}, S::fromInt(1));
    grid = {size, omega, std::vector<uint32_t>(n), std::vector<LatticeCell<S>>(n, rest), {}};
    return true;
}

// Passive smoke does not feed back into density or momentum. Flux is computed
// from the pre-step flow. Each source sends at most 3/8 by advection and
// 6/32 by diffusion. Opposite cell updates reuse the same directed flux.
template<class S> inline bool latticeSeedSmoke(BasicLiquaLattice<S>& g, uint32_t i, S mass) {
    if (!latticeShapeValid(g) || i >= g.cells.size() || g.solid[i] ||
        !(mass >= S{} && mass <= S::fromInt(1))) return false;
    if (g.smoke.empty()) g.smoke.resize(g.cells.size());
    g.smoke[i] = mass;
    return true;
}

namespace lattice_detail {
template<class S> inline void latticeSmokeTransport(BasicLiquaLattice<S>& g, std::vector<S>& next) {
    if (g.smoke.empty()) return;
    next.resize(g.cells.size());
    const auto [nx,ny,nz] = g.size;
    const auto flux = [](S mass, S along) {
        const S speed = std::clamp(along,S{},S::fromRatio(1,8));
        return mass * (S::fromRatio(1,32) + speed);
    };
    for (uint32_t i=0; i<g.cells.size(); ++i) {
        S value = g.smoke[i];
        if (!g.solid[i]) {
            const auto v = latticeMoments(g.cells[i]).velocity();
            for (uint32_t q=1; q<=6; ++q) {
                const auto& c = kLatticeDirections[q];
                const uint32_t x = uint32_t(int(i%nx)+c[0]), y = uint32_t(int(i/nx%ny)+c[1]);
                const uint32_t z = uint32_t(int(i/(nx*ny))+c[2]);
                const uint32_t j = x + nx*(y+ny*z);
                if (x>=nx || y>=ny || z>=nz || g.solid[j]) continue;
                const auto axis = latticeDirection<S>(q);
                const auto u = latticeMoments(g.cells[j]).velocity();
                value += flux(g.smoke[j],-u.dot(axis)) - flux(g.smoke[i],v.dot(axis));
            }
        }
        next[i] = value;
    }
    g.smoke.swap(next);
}

} // namespace lattice_detail

template<class S> inline bool latticeStep(BasicLiquaLattice<S>& g, std::vector<LatticeCell<S>>& scratch,
                                          std::vector<S>* smokeScratch = nullptr) {
    if (&scratch == &g.cells || smokeScratch == &g.smoke || !latticeShapeValid(g)) return false;
    std::vector<S> local;
    lattice_detail::latticeSmokeTransport(g,smokeScratch ? *smokeScratch : local);
    scratch.resize(g.cells.size());
    const auto [nx, ny, nz] = g.size;
    for (uint32_t i = 0; i < g.cells.size(); ++i) {
        if (g.solid[i]) { scratch[i] = g.cells[i]; continue; }
        LatticeCell<S> f;
        const int x = int(i % nx), y = int(i / nx % ny), z = int(i / (nx * ny));
        for (uint32_t q = 0; q < 19; ++q) {
            const auto& c = kLatticeDirections[q];
            const uint32_t sx = uint32_t(x - c[0]), sy = uint32_t(y - c[1]), sz = uint32_t(z - c[2]);
            const uint32_t j = sx + nx * (sy + ny * sz);
            const bool wall = sx >= nx || sy >= ny || sz >= nz || g.solid[j];
            f[q] = wall ? g.cells[i][c[3]] : g.cells[j][q];
        }
        scratch[i] = lattice_detail::collide(f, latticeMoments(f), g.omega);
    }
    g.cells.swap(scratch);
    return true;
}

} // namespace aiverse::fluid
