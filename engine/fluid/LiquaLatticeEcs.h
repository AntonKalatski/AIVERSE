#pragma once
#include "LiquaLattice.h"
#include "engine/sim/Simulation.h"
#include <functional>

namespace aiverse::fluid {

// Shape bounds are checked before allocating any populations. No scratch storage in saves.
inline void ioLatticeV1(Archive& ar, LiquaLattice& grid) {
    ar(grid.size[0], grid.size[1], grid.size[2], grid.omega);
    const uint32_t n = latticeCells(grid.size);
    if (!ar.ok() || !n || !(grid.omega > Real{} && grid.omega <= Real::fromInt(1)) ||
        (ar.writing() ? !latticeShapeValid(grid) : ar.remaining() < size_t(n) * (4 + 19 * 8))) {
        ar.fail();
        return;
    }
    if (!ar.writing()) {
        grid.smoke.clear();
        grid.cells.resize(n);
        grid.solid.resize(n);
    }
    for (uint32_t i = 0; i < n; ++i) {
        ar(grid.solid[i]);
        if (grid.solid[i] > 1) { ar.fail(); return; }
        for (auto& f : grid.cells[i]) {
            ar(f);
            if (!(f >= Real{} && f <= Real::fromInt(kLatticeMaxCells * 2))) { ar.fail(); return; }
        }
    }
}

inline void io(Archive& ar, LiquaLattice& grid) {
    ioLatticeV1(ar,grid);
    if (!ar.ok()) return;
    bool enabled = !grid.smoke.empty();
    ar(enabled);
    if (!ar.ok() || !enabled) return;
    if (!ar.writing()) {
        if (ar.remaining() < grid.cells.size()*8) { ar.fail(); return; }
        grid.smoke.resize(grid.cells.size());
    }
    for (auto& m : grid.smoke) {
        ar(m);
        if (!(m >= Real{} && m <= Real::fromInt(kLatticeMaxCells))) { ar.fail(); return; }
    }
}

// The optional twin returns true only after writing every destination cell.
// On refusal the CPU uses the same immutable input; scratch is shared across entities.
using LatticeRunner = std::function<bool(const LiquaLattice&, std::vector<LatticeCell<Real>>&)>;
inline void installLattice(Simulation& sim, LatticeRunner runner = {}) {
    sim.registerPersistentComponent<LiquaLattice>("liqua.lattice", 2);
    sim.registerPersistentComponentMigration<LiquaLattice>("liqua.lattice", 1, ioLatticeV1);
    sim.addSystem(SystemAccess::named("liqua.lattice").write<LiquaLattice>().stage("simulation.fluid"),
        [runner = std::move(runner), scratch = std::vector<LatticeCell<Real>>{}, smoke = std::vector<Real>{}](Simulation& s) mutable {
            s.world().each<LiquaLattice>([&](Entity, LiquaLattice& g) {
                if (!latticeShapeValid(g)) return;
                if (runner && runner(g, scratch) && scratch.size() == g.cells.size()) {
                    lattice_detail::latticeSmokeTransport(g,smoke);
                    g.cells.swap(scratch);
                } else latticeStep(g,scratch,&smoke);
            });
        });
}

} // namespace aiverse::fluid
