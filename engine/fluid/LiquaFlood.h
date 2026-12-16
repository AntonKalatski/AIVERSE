#pragma once
// LIQUA owns particles. NEREID owns the heightfield, its ports and its finite
// external reservoir. No cell is written here, even when it is still dry.
#include "LiquaNereid.h"
#include "engine/world/nereid/NereidFloodRouting.h"

namespace aiverse::fluid {

// Match a named direction and cell, never a transient port vector index.
// A link retains less than one column of water in transit, in cubic mm.
struct LiquaFloodLink {
    Entity volume = kNullEntity;
    int32_t x = 0, z = 0;
    bool release = false, enabled = true;
    uint32_t lipCm = 10, maxIntake = 256;
    int32_t jetCmPerSec = 100;
    uint64_t carryMm3 = 0;
};

inline bool validFloodLink(const LiquaFloodLink& l) {
    return l.lipCm <= 100000 && l.maxIntake && l.maxIntake <= 65536 &&
           l.jetCmPerSec >= 0 && l.jetCmPerSec <= 100000 && l.carryMm3 < 100000000000ull;
}

inline void io(Archive& a, LiquaFloodLink& l) {
    a(l.volume, l.x, l.z, l.release, l.enabled, l.lipCm, l.maxIntake, l.jetCmPerSec, l.carryMm3);
    if (!validFloodLink(l)) a.fail();
}

// Half-open bounds give shared edges to exactly one cell, also on negative terrain.
template<class S>
inline bool liquaFloodInside(BasicVec3<S> p, BasicVec3<S> lo, BasicVec3<S> hi) {
    return lo.x <= p.x && p.x < hi.x && lo.y <= p.y && p.y < hi.y && lo.z <= p.z && p.z < hi.z;
}

// A host can supply a readback from GpuLiquaFlood, one bit per world position.
// The CPU remains responsible for material, capacity and stable removal order.
using LiquaFloodMask = std::function<bool(const LiquaSolver&, Vec3, Vec3, std::vector<uint32_t>&)>;

// GPU-TWIN: exempt — owner handoff and bounded serial reservation of volume.
// Bulk particle classification uses GpuLiquaFlood. Operates on a validated grid.
inline uint32_t exchangeLiquaFlood(LiquaSolver& s, LiquaFloodLink& link,
                                   lib::nereid::WaterFloodResource& grid,
                                   const LiquaFloodMask& classify = {}) {
    namespace nw = lib::nereid;
    if (!link.enabled || !validFloodLink(link) || !s.configured() || s.params().zone ||
        grid.gridCm < 10 || grid.gridCm > 10000 || grid.externalVolumeCm > 1000000000ull ||
        grid.revision == UINT64_MAX) return 0;
    const auto index = nw::findNereidFloodCell(grid, link.x, link.z);
    if (index >= grid.cells.size()) return 0;
    const auto& cell = grid.cells[index];
    const auto kind = link.release ? nw::WaterFloodPortKind::Outflow : nw::WaterFloodPortKind::Inflow;
    const auto port = std::find_if(grid.ports.begin(), grid.ports.end(), [&](const nw::WaterFloodPort& p) {
        return p.x == link.x && p.z == link.z && p.kind == kind;
    });
    if (port == grid.ports.end() || (!link.release && cell.volumeCm && cell.waterBody != port->waterBody))
        return 0;

    // 1 cm * cell area, converted to mm^3. Quantize the rest spacing once
    // at the millimetre boundary, identically in both directions. Never
    // multiply the entire reservoir by cell area (may exceed uint64_t).
    const uint64_t column = uint64_t(grid.gridCm) * grid.gridCm * 1000;
    const Real spacing = s.params().spacing * s.params().h;
    if (link.carryMm3 >= column || !(spacing > Real{} && spacing <= Real::fromInt(1))) return 0;
    const auto mm = (spacing * Real::fromInt(1000) + Real::fromRatio(1, 2)).toInt();
    if (mm <= 0) return 0;
    const uint64_t particle = uint64_t(mm) * mm * mm;
    const auto cm = [](int64_t n) { return Real::fromRatio(n, 100); };
    const int64_t x = grid.originXcm + int64_t(link.x) * grid.gridCm;
    const int64_t z = grid.originZcm + int64_t(link.z) * grid.gridCm;
    const auto before = grid.externalVolumeCm;
    if (link.release) {
        // One nozzle sample per tick. Debit only after insertion succeeds.
        const uint64_t debit = link.carryMm3 >= particle ? 0 :
            (particle - link.carryMm3 + column - 1) / column;
        if (debit > before) return 0;
        const Vec3 point{Real::fromRatio(2*x + grid.gridCm, 200),
                         cm(int64_t(cell.groundCm) + cell.volumeCm) + spacing,
                         Real::fromRatio(2*z + grid.gridCm, 200)};
        const auto& p = s.params();
        const Real radius = p.particleRadius * p.h;
        const Vec3 r{radius, radius, radius};
        if (!liquaFloodInside(point, p.boxLo + r, p.boxHi - r)) return 0;
        if (!s.addParticle(point, {cm(cell.flowXcmPerSec), cm(link.jetCmPerSec), cm(cell.flowZcmPerSec)}))
            return 0;
        link.carryMm3 = link.carryMm3 + debit * column - particle;
        grid.externalVolumeCm -= debit;
        if (debit) ++grid.revision;
        return 1;
    }

    const Vec3 lo{cm(x), cm(cell.groundCm), cm(z)};
    const Vec3 hi{cm(x + grid.gridCm), cm(int64_t(cell.groundCm) + std::max(cell.volumeCm, link.lipCm)),
                  cm(z + grid.gridCm)};
    std::vector<uint32_t> mask;
    const bool ready = classify && classify(s, lo, hi, mask) && mask.size() == s.size();
    uint32_t taken = 0;
    for (size_t i = s.size(); i-- > 0 && taken < link.maxIntake;) {
        if (s.materials()[i] != 0 || s.frozen(i)) continue;
        if (!(ready ? mask[i] != 0 : liquaFloodInside(s.worldPosition(i), lo, hi))) continue;
        const uint64_t total = link.carryMm3 + particle;
        const uint64_t credit = total / column;
        if (credit > 1000000000ull - grid.externalVolumeCm) break;
        if (!s.removeParticle(i)) break;
        link.carryMm3 = total % column;
        grid.externalVolumeCm += credit;
        ++taken;
    }
    if (grid.externalVolumeCm != before) ++grid.revision;
    return taken;
}

inline void installLiquaFlood(Simulation& sim, LiquaFloodMask classify = {}) {
    sim.registerPersistentComponent<LiquaFloodLink>("liqua.flood", 1);
    sim.addSystem(SystemAccess::named("liqua.flood")
                      .read<lib::nereid::WaterBodyComponent, LiquaZone>()
                      .write<LiquaVolume, LiquaFloodLink>()
                      .writeResource<lib::nereid::WaterFloodResource>()
                      .hasOrderedEffects().stage("simulation.fluid"),
                  [classify = std::move(classify)](Simulation& current) {
        namespace nw = lib::nereid;
        World& w = current.world();
        if (!w.resourceConst<nw::WaterFloodResource>()) return;
        w.eachExisting<LiquaFloodLink>([&](Entity, LiquaFloodLink& link) {
            if (!link.enabled || !w.alive(link.volume) || liquaVolumeHasZone(w, link.volume)) return;
            auto* volume = w.tryGet<LiquaVolume>(link.volume);
            if (!volume || !volume->enabled || volume->solverBlocked) return;
            auto& flood = *w.resource<nw::WaterFloodResource>();
            if (!link.release) {
                for (const auto& p : flood.ports) {
                    if (p.x != link.x || p.z != link.z || p.kind != nw::WaterFloodPortKind::Inflow) continue;
                    auto* body = w.tryGetConst<nw::WaterBodyComponent>(p.waterBody);
                    if (!body || !w.alive(p.waterBody) || !nw::validWaterBody(*body)) return;
                }
            }
            exchangeLiquaFlood(volume->solver, link, flood, classify);
        });
    });
}

} // namespace aiverse::fluid
