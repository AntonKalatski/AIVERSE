#pragma once
// LIQUA in the ECS: liquid volumes, emitters, drains and bodies are components on entities; one system advances
// every volume per simulation tick. All state that affects the simulation (particles, emitter travel, counters,
// body impulses) lives in these components, is saved through the persistent ECS registry and hashed with bits().
//
//   LiquaVolume       a container of liquid: solver parameters, static SDF geometry and the particles.
//   LiquaEmitterLink  a nozzle feeding a volume (state: travel, emitted count).
//   LiquaDrainLink    a box that removes liquid from a volume (sink, hand-over to NEREID water).
//   LiquaBodyLink     an entity with a WorldTransform that the liquid collides with; after each tick it holds the
//                     impulse the liquid gave it. The body's owner (a physics engine bridge, a gameplay integrator)
//                     applies that impulse; LIQUA never moves bodies itself.
//   LiquaLook         how a volume looks (preset per material slot, splat radius). Presentation only: integers,
//                     never read by the solver; saved so a loaded game draws the same.
//
// Install once during Simulation setup: aiverse::fluid::install(sim) (LiquaInstall.h).
#include "Liqua.h"
#include "LiquaFlip.h"
#include "engine/core/Archive.h"
#include "engine/core/ECS.h"
#include "engine/sim/CommonComponents.h"
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace aiverse::fluid {

struct LiquaVolume {
    LiquaSolver solver;           // parameters, SDF, particles (persistent); scratch buffers are rebuilt per step
    uint32_t substeps = 2;        // solver substeps per simulation tick (params.dt each)
    bool enabled = true;
    bool flip = false;           // v4: explicit per-volume selection, legacy scenes use PBF
    bool solverBlocked = false;  // v4: refused FLIP batch, simulation can correct the input and retry
    uint64_t steps = 0;           // substeps run so far
    uint64_t lost = 0;            // open volumes: particles removed for leaving the limit (v2)
};

inline constexpr uint8_t kLiquaLookAuto = 255; // no preset recorded: the view guesses from the material
struct LiquaLook {
    std::array<uint8_t, kLiquaMaxMaterials> presets{kLiquaLookAuto, kLiquaLookAuto, kLiquaLookAuto, kLiquaLookAuto,
                                                    kLiquaLookAuto, kLiquaLookAuto, kLiquaLookAuto, kLiquaLookAuto};
    uint32_t radiusMm = 0; // splat radius in millimetres; 0 = 0.6 * spacing * h
    uint8_t resolution = 0;  // surface passes: 0 auto (half on the web and phones), 1 full, 2 half (v2)
    uint8_t walls = 0;       // 1: draw the container's walls as glass (v2)
    bool mesh = false;       // v3: request a native surface for this volume
};

struct LiquaEmitterLink {
    Entity volume = kNullEntity;
    BasicLiquaEmitter<Real> emitter;
    uint64_t emitted = 0;
};

struct LiquaDrainLink {
    Entity volume = kNullEntity;
    Vec3 lo{}, hi{};              // world box, metres
    bool enabled = true;
    uint64_t removed = 0;
};

struct LiquaBodyLink {
    Entity volume = kNullEntity;
    LiquaShape shape = LiquaShape::Box;
    Vec3 halfExtents{};           // metres (sphere: radius in x)
    Vec3 impulse{};               // output: world N*s over the last tick
    Vec3 angularImpulse{};        // output: world N*m*s about the body centre over the last tick
};

// World-space LIQUA body of an entity's transform (rotation quaternion to axes).
inline BasicLiquaBody<Real> liquaBodyFrom(const LiquaBodyLink& link, const WorldTransform& t) {
    BasicLiquaBody<Real> b;
    b.shape = link.shape;
    b.center = t.position;
    b.halfExtents = link.halfExtents;
    const Real x = t.rotation.x, y = t.rotation.y, z = t.rotation.z, w = t.rotation.w;
    const Real one = Real::fromInt(1), two = Real::fromInt(2);
    b.axes[0] = {one - two * (y * y + z * z), two * (x * y + w * z), two * (x * z - w * y)};
    b.axes[1] = {two * (x * y - w * z), one - two * (x * x + z * z), two * (y * z + w * x)};
    b.axes[2] = {two * (x * z + w * y), two * (y * z - w * x), one - two * (x * x + y * y)};
    return b;
}

// Runs `count` solver substeps of a volume somewhere else (the GPU twin, LiquaGpuStep.h: all of them in one GPU
// frame) and returns true; before(s) must be called right before substep s (it runs the emitters, which only append
// particles). Returns false to let stepVolumes run them on the CPU: the hook must then not have changed the
// existing particles (stepVolumes drops the appended ones and restores the emitters), so a refusal half way is
// harmless. Must give the same state as `count` x (before, step) in the
// deterministic mode. count is 1 when the volume has bodies (their impulses are read after every substep).
using LiquaSubstep = std::function<bool(Entity volume, LiquaSolver& solver, uint32_t count,
                                        const std::function<void(uint32_t)>& before)>;

// Advances every enabled volume by one tick: bodies from their transforms, then per substep emitters, solver step
// and body impulses, then the drains once (they act per tick, so the substeps of a tick can run as one batch).
// Iteration follows the component pools' dense order, which the registry saves.
inline void stepVolumes(World& world, const LiquaSubstep& substep = {}, FlipWork<Real>* shared = nullptr) {
    FlipWork<Real> local;
    const LiquaSubstep flip = flipSubstep(shared ? *shared : local);
    world.eachExisting<LiquaVolume>([&](Entity ve, LiquaVolume& vol) {
        if (!vol.enabled || !vol.solver.configured() || vol.substeps == 0) return;
        std::vector<BasicLiquaBody<Real>> bodies;
        std::vector<LiquaBodyLink*> links;
        world.eachExisting<LiquaBodyLink>([&](Entity be, LiquaBodyLink& link) {
            if (link.volume != ve) return;
            link.impulse = {};
            link.angularImpulse = {};
            const WorldTransform* t = world.tryGetConst<WorldTransform>(be);
            if (!t || bodies.size() >= kLiquaMaxBodies) return;
            bodies.push_back(liquaBodyFrom(link, *t));
            links.push_back(&link);
        });
        vol.solver.setBodies(bodies);
        std::vector<LiquaEmitterLink*> emitters;
        world.eachExisting<LiquaEmitterLink>([&](Entity, LiquaEmitterLink& e) { if (e.volume == ve) emitters.push_back(&e); });
        const auto emit = [&](uint32_t) { for (auto* e : emitters) e->emitted += vol.solver.emit(e->emitter); };
        const auto& run = vol.flip ? flip : substep;
        vol.solverBlocked = false;
        const uint32_t batch = links.empty() ? vol.substeps : 1u;
        for (uint32_t s = 0; s < vol.substeps; s += batch) {
            bool done = false;
            if (run) {
                // A refusal leaves the old particles untouched; only emitted ones were appended (and the emitters
                // advanced): drop those from the end and restore the emitters, then the CPU runs the batch.
                const size_t n0 = vol.solver.size();
                std::vector<LiquaEmitterLink> saved;
                for (auto* e : emitters) saved.push_back(*e);
                done = run(ve, vol.solver, batch, emit);
                if (!done) {
                    while (vol.solver.size() > n0) vol.solver.removeParticle(vol.solver.size() - 1);
                    for (size_t k = 0; k < emitters.size(); ++k) *emitters[k] = saved[k];
                    // An explicit scene choice never silently switches to the particle solver.
                    if (vol.flip) { vol.solverBlocked = true; return; }
                }
            }
            if (!done)
                for (uint32_t k = 0; k < batch; ++k) { emit(k); vol.solver.step(); }
            vol.steps += batch;
            for (size_t b = 0; b < links.size(); ++b) {
                links[b]->impulse += vol.solver.bodyImpulse(b);
                links[b]->angularImpulse += vol.solver.bodyAngularImpulse(b);
            }
        }
        world.eachExisting<LiquaDrainLink>([&](Entity, LiquaDrainLink& d) {
            if (d.volume == ve && d.enabled) d.removed += vol.solver.drainBox(d.lo, d.hi);
        });
        vol.lost += vol.solver.removeOutsideLimit();   // open volumes: what fell off the world
    });
}

// ---- persistence (portable field order; schema versions in LiquaInstall.h) ----
inline void io(Archive& a, BasicLiquaMaterial<Real>& m) {
    a(m.viscosity, m.viscosityCold, m.hotTemp, m.coldTemp, m.cohesion, m.coolRate, m.diffusion, m.solidTemp,
      m.yieldSpeed, m.solidifies);
}
inline void ioLiquaParamsV1(Archive& a, LiquaParams& p) {
    a(p.h, p.spacing, p.dt, p.gravity, p.boxLo, p.boxHi, p.iterations, p.relaxation, p.tensileK, p.tensileDq,
      p.particleRadius, p.maxNeighbors, p.density, p.ambientTemp);
    for (auto& m : p.materials) io(a, m);
}
inline void ioLiquaParamsV2(Archive& a, LiquaParams& p) {   // v2: open bounds and their limit
    ioLiquaParamsV1(a, p);
    a(p.open, p.limitLo, p.limitHi);
}
inline void io(Archive& a, LiquaParams& p) {   // v3: the particle zone (LiquaZone.h)
    ioLiquaParamsV2(a, p);
    a(p.zone, p.zoneX, p.zoneZ, p.zoneRadius, p.zoneTop, p.zoneBottom);
}
inline void io(Archive& a, BasicLiquaSdf<Real>& g) {
    a(g.dims[0], g.dims[1], g.dims[2], g.origin, g.cell, g.values);
}
template <int Version = 5>
inline void ioLiquaVolume(Archive& a, LiquaVolume& v) {
    LiquaParams params = v.solver.params();
    BasicLiquaSdf<Real> sdf;
    std::vector<Vec3> x, vel;
    std::vector<uint32_t> mat;
    std::vector<Real> temp;
    bool configured = v.solver.configured();
    if (a.writing()) {
        // The solver keeps the SDF in kernel units; save the world-unit grid it was built from.
        const auto& k = v.solver.sdf();
        if (!k.values.empty()) {
            sdf.dims = k.dims;
            sdf.origin = params.boxLo + k.origin * params.h;
            sdf.cell = k.cell * params.h;
            sdf.values.resize(k.values.size());
            for (size_t i = 0; i < k.values.size(); ++i) sdf.values[i] = k.values[i] * params.h;
        }
        x = v.solver.positions(); vel = v.solver.velocities(); mat = v.solver.materials(); temp = v.solver.temperatures();
    }
    a(configured);
    if constexpr (Version == 1) ioLiquaParamsV1(a, params);
    else if constexpr (Version == 2) ioLiquaParamsV2(a, params);
    else io(a, params);
    a(sdf, x, vel, mat, temp, v.substeps, v.enabled, v.steps);
    if constexpr (Version >= 2) a(v.lost);
    if constexpr (Version >= 4) a(v.flip, v.solverBlocked);
    else if (!a.writing()) v.flip = v.solverBlocked = false;
    if (!a.ok()) return;
    if (!a.writing()) {
        v.solver = {};
        if (configured && (!v.solver.configure(params) || !v.solver.setSdf(sdf) ||
                           !v.solver.setState(x,vel,mat,temp))) { a.fail(); return; }
    }
    if constexpr (Version >= 5) {
        bool apic = v.solver.apic();
        a(apic);
        if (!a.ok() || !apic) return;
        if (!v.flip || !configured || v.solver.size() > 32768 ||
            (!a.writing() && a.remaining() < v.solver.size()*9*8)) { a.fail(); return; }
        if (!a.writing()) v.solver.setApic(true);
        for (size_t i=0; i<v.solver.size(); ++i)
            for (auto& coefficient : v.solver.affineAt(i)) {
                a(coefficient);
                const auto limit = Real::fromInt(10000000);
                if (!(coefficient >= -limit && coefficient <= limit)) { a.fail(); return; }
            }
    }
}
inline void io(Archive& a, LiquaVolume& v) { ioLiquaVolume<5>(a, v); }
inline void ioLiquaVolumeV4(Archive& a, LiquaVolume& v) { ioLiquaVolume<4>(a, v); }
inline void ioLiquaVolumeV3(Archive& a, LiquaVolume& v) { ioLiquaVolume<3>(a, v); }
inline void ioLiquaVolumeV1(Archive& a, LiquaVolume& v) { ioLiquaVolume<1>(a, v); }
inline void ioLiquaVolumeV2(Archive& a, LiquaVolume& v) { ioLiquaVolume<2>(a, v); }
inline void io(Archive& a, BasicLiquaEmitter<Real>& e) {
    a(e.position, e.velocity, e.radius, e.material, e.temperature, e.enabled, e.travel);
}
inline void io(Archive& a, LiquaEmitterLink& e) { a(e.volume, e.emitter, e.emitted); }
inline void io(Archive& a, LiquaDrainLink& d) { a(d.volume, d.lo, d.hi, d.enabled, d.removed); }
inline void ioLiquaLookV2(Archive& a, LiquaLook& l) {
    if (!a.writing()) l.mesh = false;
    for (auto& p : l.presets) a(p);
    a(l.radiusMm, l.resolution, l.walls);
}
inline void io(Archive& a, LiquaLook& l) {
    ioLiquaLookV2(a, l);
    a(l.mesh);
}
inline void ioLiquaLookV1(Archive& a, LiquaLook& l) {
    if (!a.writing()) l.mesh = false;
    for (auto& p : l.presets) a(p);
    a(l.radiusMm);
    l.resolution = 0;
    l.walls = 0;
}
inline void io(Archive& a, LiquaBodyLink& b) { a(b.volume, b.shape, b.halfExtents, b.impulse, b.angularImpulse); }

} // namespace aiverse::fluid
