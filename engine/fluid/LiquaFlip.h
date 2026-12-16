#pragma once
// Closed-box FLIP using the LIQUA particle store. Grid values are derived scratch,
// in kernel units. Cell i owns its three high faces. Exterior normal velocity is zero.
#include "Liqua.h"
#include <algorithm>

namespace aiverse::fluid {

struct FlipGrid {
    std::array<uint32_t,3> size{}, stride{};
    uint32_t count = 0;
    uint32_t coord(uint32_t i, uint32_t a) const { return i / stride[a] % size[a]; }
};

template<class S> struct FlipWork {
    struct Cell {
        std::array<S,3> face{}, weight{};
        bool fluid = false;
    };
    FlipGrid grid;
    std::vector<Cell> cells;
    std::vector<S> pressure, next;
    std::vector<BasicVec3<S>> rollbackX, rollbackV;
    std::vector<typename BasicLiquaSolver<S>::Affine> rollbackAffine;
};

template<class S> inline std::array<S,3> flipAxes(BasicVec3<S> v) { return {v.x,v.y,v.z}; }

template<class S> inline bool flipWater(const BasicLiquaMaterial<S>& m) {
    return !m.solidifies && m.viscosity == S::fromRatio(1,50) && m.cohesion == S{} &&
           m.diffusion == S{} && m.coolRate == S{} && m.yieldSpeed == S{} && m.hotTemp <= m.coldTemp;
}

template<class S> inline bool flipGrid(const BasicLiquaSolver<S>& solver, FlipGrid& grid) {
    if (!solver.configured() || solver.params().open || !solver.bodies().empty() ||
        !solver.sdf().values.empty() || solver.size() > 32768 ||
        solver.velocities().size() != solver.size() || solver.materials().size() != solver.size()) return false;
    if (solver.apic() && solver.affine().size() != solver.size()) return false;
    const auto lo = flipAxes(solver.constants().lo), hi = flipAxes(solver.constants().hi);
    const auto size = flipAxes(solver.constants().size);
    grid.count = 1;
    for (uint32_t a=0; a<3; ++a) {
        if (!(size[a] >= S::fromRatio(99,100) && size[a] <= S::fromRatio(6401,100))) return false;
        const auto n = uint32_t((size[a] + S::fromRatio(1,2)).toInt());
        if (fxAbs(size[a]-S::fromInt(n)) > S::fromRatio(1,100)) return false;
        // A clamped coordinate must always map back to this grid on the next step.
        if (!(lo[a] >= S{} && lo[a] < hi[a] && hi[a] < S::fromInt(n))) return false;
        grid.size[a] = n;
        grid.stride[a] = grid.count;
        grid.count *= n;
    }
    if (grid.count > 16384 || grid.count * solver.size() > 4194304) return false;
    for (size_t j=0; j<solver.size(); ++j) {
        const auto x = flipAxes(solver.positions()[j]);
        if (solver.materials()[j] >= kLiquaMaxMaterials) return false;
        const auto& m = solver.params().materials[solver.materials()[j]];
        if (!flipWater(m)) return false;
        for (uint32_t a=0; a<3; ++a)
            if (!(x[a] >= S{} && x[a] < S::fromInt(grid.size[a]))) return false;
    }
    return true;
}

namespace flip_detail {
template<class S> inline uint32_t locate(const FlipGrid& g, std::array<S,3>& x) {
    uint32_t i = 0;
    for (uint32_t a=0; a<3; ++a) {
        auto k = uint32_t(x[a].toInt());
        x[a] -= S::fromInt(k);
        i += k*g.stride[a];
    }
    return i;
}

// Trilinear basis on one staggered face lattice. Ghost faces at sealed walls
// contribute zero normal velocity. Tangential sampling uses constant extension.
template<class S, class F>
inline void eachFace(const FlipGrid& g, const std::array<S,3>& x, uint32_t a, F visit) {
    const S one = S::fromInt(1), half = S::fromRatio(1,2);
    std::array<S,3> offset{}, f{}, slope{};
    std::array<int,3> base{};
    for (uint32_t t=0; t<3; ++t) {
        offset[t] = a==t ? one : half;
        const S pos = x[t]-offset[t], last = S::fromInt(g.size[t]-1);
        const S s = a==t ? pos : std::clamp(pos,S{},last);
        slope[t] = a==t || (pos>S{} && pos<last) ? one : S{};
        base[t] = s < S{} ? -1 : int(s.toInt());
        f[t] = s-S::fromInt(base[t]);
    }
    for (uint32_t b=0; b<8; ++b) {
        uint32_t i = 0;
        std::array<S,3> w{}, dw{}, dx{};
        bool valid = true;
        for (uint32_t t=0; t<3; ++t) {
            const int bit = (b>>t)&1u;
            const int k = base[t]+bit;
            if (k<0 || k+int(t==a)>=int(g.size[t])) { valid = false; break; }
            i += uint32_t(k)*g.stride[t];
            w[t] = bit ? f[t] : one-f[t];
            dw[t] = bit ? slope[t] : -slope[t];
            dx[t] = S::fromInt(k)+offset[t]-x[t];
        }
        if (!valid) continue;
        const std::array<S,3> gradient{dw[0]*w[1]*w[2],w[0]*dw[1]*w[2],w[0]*w[1]*dw[2]};
        visit(i,w[0]*w[1]*w[2],dx,gradient);
    }
}

// Project with damped Jacobi. Dry neighbours have atmospheric pressure, walls
// are removed from the stencil. Pressure includes dt / (density * cell size).
template<class S> inline S change(const FlipWork<S>& w, uint32_t i, uint32_t a, S gravity) {
    return gravity + (w.pressure[i] - w.pressure[i+w.grid.stride[a]]);
}
} // namespace flip_detail

template<class S> inline bool flipStep(BasicLiquaSolver<S>& solver, FlipWork<S>& w, uint32_t iterations = 24) {
    if (!iterations || iterations > 64 || !flipGrid(solver,w.grid)) return false;
    const FlipGrid& g = w.grid;
    const S one = S::fromInt(1);
    const auto gravity = flipAxes(solver.constants().gravityDt);
    w.cells.assign(g.count,{});
    w.pressure.assign(g.count,{});
    w.next.resize(g.count);
    // Linear transfer along the face normal, constant along the two tangents.
    for (size_t j=0; j<solver.size(); ++j) {
        auto f = flipAxes(solver.positions()[j]);
        const auto v = flipAxes(solver.velocities()[j]);
        const uint32_t i = flip_detail::locate(g,f);
        w.cells[i].fluid = true;
        for (uint32_t a=0; a<3; ++a) {
            if (solver.apic()) {
                const auto& matrix = solver.affine()[j];
                flip_detail::eachFace(g,flipAxes(solver.positions()[j]),a,
                    [&](uint32_t k, S weight, const auto& dx, const auto&) {
                        S value = v[a];
                        for (uint32_t t=0; t<3; ++t) value += matrix[3*a+t]*dx[t];
                        w.cells[k].face[a] += value*weight;
                        w.cells[k].weight[a] += weight;
                    });
                continue;
            }
            auto deposit = [&](uint32_t k, S weight) {
                w.cells[k].face[a] += v[a]*weight;
                w.cells[k].weight[a] += weight;
            };
            if (g.coord(i,a)+1 < g.size[a]) deposit(i,f[a]);
            if (g.coord(i,a)) deposit(i-g.stride[a],one-f[a]);
        }
    }
    for (auto& cell : w.cells)
        for (uint32_t a=0; a<3; ++a)
            if (cell.weight[a] > S{}) cell.face[a] = cell.face[a]/cell.weight[a];
    for (uint32_t t=0; t<iterations; ++t) {
        for (uint32_t i=0; i<g.count; ++i) {
            if (!w.cells[i].fluid) { w.next[i] = {}; continue; }
            uint32_t count = 0;
            S residual{};
            for (uint32_t a=0; a<3; ++a) {
                const auto k = g.stride[a], c = g.coord(i,a);
                if (c+1 < g.size[a]) {
                    residual += w.pressure[i+k] - (w.cells[i].face[a]+gravity[a]);
                    ++count;
                }
                if (c) {
                    residual += w.pressure[i-k] + (w.cells[i-k].face[a]+gravity[a]);
                    ++count;
                }
            }
            w.next[i] = count ? (w.pressure[i] + residual/S::fromInt(count)*S::fromInt(2))/S::fromInt(3) : S{};
        }
        w.pressure.swap(w.next);
    }
    const auto lo = flipAxes(solver.constants().lo), hi = flipAxes(solver.constants().hi);
    for (size_t j=0; j<solver.size(); ++j) {
        auto x = flipAxes(solver.positions()[j]), f = x;
        auto v = flipAxes(solver.velocities()[j]);
        const uint32_t i = flip_detail::locate(g,f);
        for (uint32_t a=0; a<3; ++a) {
            if (solver.apic()) {
                auto& matrix = solver.affineAt(j);
                v[a] = S{};
                for (uint32_t t=0; t<3; ++t) matrix[a*3+t] = S{};
                // Derivatives of the same interpolation reproduce all nine coefficients.
                flip_detail::eachFace(g,flipAxes(solver.positions()[j]),a,
                    [&](uint32_t k, S weight, const auto&, const auto& gradient) {
                        const S face = w.cells[k].face[a]+flip_detail::change(w,k,a,gravity[a]);
                        v[a] += face*weight;
                        for (uint32_t t=0; t<3; ++t) matrix[a*3+t] += face*gradient[t];
                    });
            } else {
                S original{}, delta{};
                auto sample = [&](uint32_t k, S weight) {
                    original += w.cells[k].face[a]*weight;
                    delta += flip_detail::change(w,k,a,gravity[a])*weight;
                };
                if (g.coord(i,a)+1 < g.size[a]) sample(i,f[a]);
                if (g.coord(i,a)) sample(i-g.stride[a],one-f[a]);
                // 95% FLIP velocity increment and 5% PIC damping.
                v[a] += delta + (original-v[a])*S::fromRatio(1,20);
            }
            x[a] += v[a]*solver.params().dt;
            if (x[a] < lo[a]) { x[a] = lo[a]; v[a] = S{}; }
            if (x[a] > hi[a]) { x[a] = hi[a]; v[a] = S{}; }
        }
        solver.mutablePositions()[j] = {x[0],x[1],x[2]};
        solver.mutableVelocities()[j] = {v[0],v[1],v[2]};
    }
    return true;
}

// Host opt-in via install(sim,...). Restore pre-batch positions and velocities on
// refusal. The existing stepVolumes hook then drops appended particles and rewinds emitters.
inline auto flipSubstep(FlipWork<Real>& work) {
    return [&work](auto, LiquaSolver& s, uint32_t n, const auto& before) {
        FlipGrid g;
        if (!flipGrid(s,g)) return false;
        auto& x = work.rollbackX;
        auto& v = work.rollbackV;
        x = s.positions();
        v = s.velocities();
        work.rollbackAffine = s.affine();
        for (uint32_t k=0; k<n; ++k) {
            before(k);
            if (flipStep(s,work)) continue;
            for (size_t j=0; j<work.rollbackAffine.size(); ++j) s.affineAt(j) = work.rollbackAffine[j];
            std::copy(x.begin(),x.end(),s.mutablePositions().begin());
            std::copy(v.begin(),v.end(),s.mutableVelocities().begin());
            return false;
        }
        return true;
    };
}

} // namespace aiverse::fluid
