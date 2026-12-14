// PHYSIS tornado (2026-11-22): a moving vortex as a deterministic ECS phenomenon.
//
// A tornado is an ordinary StormEvent (kind Tornado, PhysisStorm.h: tangential
// + inflow + updraft wind that every PHYSIS wind reader already sees through
// windWithStormsAt) plus a TornadoTrack on the same entity that adds:
//   * a path: authored drift, deterministic wander (own RNG state) or waypoints;
//   * a life: start / duration of the StormEvent and a spin-up / decay ramp that
//     scales the vortex wind (TornadoTrack::intensity, 0..1);
//   * effects on the world, once per committed PHYSIS tick:
//       - fire (PhysisDisasters HazardCell): blown out in the core, fanned in
//         the ring (only where fuel remains);
//       - debris: light pieces torn up in the core, carried by the same wind
//         (quadratic drag + PHYSIS gravity), landing and expiring
//         (TornadoDebrisField resource — no entities, so other modules'
//         entity allocation is not disturbed);
//       - opt-in host objects (Transform + NatureCarriable): lifted when the
//         wind exceeds their lift speed, carried, dropped;
//       - damage to host entities with a Transform through a host callback
//         (Simulation: GameModule::environmentDamage) — the module applies its
//         own health / armour rules, PHYSIS keeps no health copy;
//       - vegetation: trees/structures with NatureStress receivers already load
//         from windWithStormsAt (forces -> nature stress -> fracture outbox).
// Fixed-point only, stable entity-index order, explicit RNG: lockstep / replay
// safe. No renderer, audio, Box3D, NEREID, TerraWeave or game-specific dependency.
//
// Optional TornadoNature on the same entity (PhysisTornadoNature.h, every map
// tornado has one) adds the fire whirl (drawn fire -> fireness, ignition,
// embers, heat damage), water (land tornado weakens over water, waterspouts)
// and ground scour. Without it the pass is exactly the one above.
#pragma once
#include "PhysisStorm.h"
#include "PhysisTornadoNature.h"
#include "engine/core/Archive.h"
#include "engine/core/FixedMath.h"
#include "engine/sim/CommonComponents.h"
#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace aiverse::physis {

enum class TornadoPathMode : std::uint8_t { Drift = 0, Wander = 1, Waypoints = 2 };

// Lives on the StormEvent entity. All rates are per committed PHYSIS tick
// (the map loader converts authored per-second values with the tick rate).
struct TornadoTrack {
    TornadoPathMode mode = TornadoPathMode::Drift;
    Real speedPerTick{};            // metres per tick (Wander, Waypoints)
    Real heading{};                 // turns [0,1): 0 = +X, 0.25 = +Z
    Real turnPerTick{};             // max random heading change per tick, turns
    std::uint64_t rng = 1;           // explicit RNG state (wander, debris)
    Vec3 boundsMin{}, boundsMax{};   // x/z wander box; empty box = PHYSIS grid
    std::vector<Vec3> waypoints;     // x/z, y ignored
    std::uint32_t nextWaypoint = 0;
    bool loop = false;
    std::uint32_t rampTicks = 0;     // spin-up and decay
    Real baseTangential{}, baseUpdraft{}, baseInflow{};
    Real intensity{};               // 0..1 published every tick
    Vec3 lastMove{};                 // last tick's displacement (presentation)
    // effects
    Real damagePerTick{};           // at intensity 1 inside the core
    Real damageRadiusMeters{};      // 0 = 2 x core (eye) radius
    Real fireSuppression{};         // share of core fire removed per tick, 0..1
    Real fireFanning{};             // relative ring fire growth per tick, 0..1
    std::uint32_t maxDebris = 0;
    Real debrisPerTick{};           // spawn rate at intensity 1
    Real debrisAccumulator{};
    Real debrisMassKg = Real::fromRatio(1, 2);
    Real debrisAreaSqMeters = Real::fromRatio(1, 20);
    std::uint32_t debrisLifeTicks = 400;
};

struct TornadoDebrisPiece {
    std::uint32_t id = 0;            // stable presentation key
    Entity owner{};                  // tornado entity that tore it up
    Vec3 position{}, velocity{};     // metres, m/s
    Real massKg = Real::fromRatio(1, 2);
    Real areaSqMeters = Real::fromRatio(1, 20);
    std::uint32_t ageTicks = 0, lifeTicks = 400;
    std::uint32_t restTicks = 0;     // ticks on the ground
    bool airborne = true;
};

struct TornadoDebrisField {
    std::vector<TornadoDebrisPiece> pieces; // creation order (stable)
    std::uint32_t nextId = 1;
};

// Opt-in for host objects (crates, barrels, props, light vehicles) that the
// wind may carry. PHYSIS writes Transform::pos only while airborne. Do not put
// it on bodies a physics engine (Box3D) owns: use applyPhysisToBody there.
struct NatureCarriable {
    Real massKg = Real::fromInt(5);
    Real areaSqMeters = Real::fromRatio(1, 4);
    Real dragCoefficient = Real::fromInt(1);
    Real liftWindSpeed = Real::fromInt(20); // horizontal m/s that lifts it
    Vec3 velocity{};
    Real groundY{};                 // where it rests (set when lifted)
    std::uint32_t airborneTicks = 0;
    bool airborne = false;
    bool enabled = true;
};

inline void io(Archive& a, TornadoTrack& v) {
    a(v.mode, v.speedPerTick, v.heading, v.turnPerTick, v.rng, v.boundsMin,
      v.boundsMax, v.waypoints, v.nextWaypoint, v.loop, v.rampTicks,
      v.baseTangential, v.baseUpdraft, v.baseInflow, v.intensity, v.lastMove,
      v.damagePerTick, v.damageRadiusMeters, v.fireSuppression, v.fireFanning,
      v.maxDebris, v.debrisPerTick, v.debrisAccumulator, v.debrisMassKg,
      v.debrisAreaSqMeters, v.debrisLifeTicks);
}
inline void io(Archive& a, TornadoDebrisPiece& v) {
    a(v.id, v.owner, v.position, v.velocity, v.massKg, v.areaSqMeters,
      v.ageTicks, v.lifeTicks, v.restTicks, v.airborne);
}
inline void io(Archive& a, TornadoDebrisField& v) { a(v.pieces, v.nextId); }
inline void io(Archive& a, NatureCarriable& v) {
    a(v.massKg, v.areaSqMeters, v.dragCoefficient, v.liftWindSpeed, v.velocity,
      v.groundY, v.airborneTicks, v.airborne, v.enabled);
}

// Host damage: target entity (has a Transform), amount (host units, e.g. hp),
// source = the tornado entity. Called in stable entity-index order.
// waterDepth: open surface water at (x, z) in metres (0 = dry), from the host
// (Simulation: GameModule::environmentWaterDepth). Must be deterministic.
struct TornadoHooks {
    Real secondsPerTick = Real::fromRatio(1, 20);
    void* user = nullptr;
    void (*damage)(void* user, Entity target, Real amount, Entity source) = nullptr;
    Real (*waterDepth)(void* user, Real x, Real z) = nullptr;
};

struct TornadoTickStats {
    std::uint32_t active = 0, debris = 0, carried = 0, damaged = 0;
    std::uint32_t embers = 0, ignitions = 0, scoured = 0;
};

namespace tornado_detail {
inline std::uint64_t nextRandom(std::uint64_t& state) {
    state = mix64(state + 0x9e3779b97f4a7c15ull);
    return state;
}
// Uniform in [-1, 1) as Fixed.
inline Real signedUnit(std::uint64_t& state) {
    const auto r = nextRandom(state);
    return fromQ16(std::int64_t(r >> 47) - kQ16One);
}
// Uniform in [0, 1).
inline Real unit(std::uint64_t& state) {
    return fromQ16(std::int64_t(nextRandom(state) >> 48));
}
inline Real wrapTurns(Real t) {
    std::int64_t r = q16(t) % kQ16One;
    if (r < 0) r += kQ16One;
    return fromQ16(r);
}
inline Real horizontalDistance(Vec3 a, Vec3 b) {
    const Real dx = a.x - b.x, dz = a.z - b.z;
    // Guard Q47.16 overflow for far-apart points: callers cull by box first.
    if (fxAbs(dx) > Real::fromInt(1000000) || fxAbs(dz) > Real::fromInt(1000000))
        return Real::fromInt(2000000);
    return fxSqrt(dx * dx + dz * dz);
}
// 1 inside the core, linear to 0 at `outer`.
inline Real falloff(Real distance, Real core, Real outer) {
    if (distance <= core) return Real::fromInt(1);
    if (distance >= outer || outer <= core) return Real{};
    return (outer - distance) / (outer - core);
}
inline Real groundAt(const World& world, Vec3 p, Real fallback) {
    const Entity cell = cellAtPosition(world, p);
    if (cell == kNullEntity) return fallback;
    const auto* c = world.tryGetConst<Cell>(cell);
    return c ? c->elevation : fallback;
}
// One explicit-Euler step of a wind-carried point mass. Quadratic drag
// relaxes velocity toward the local wind without overshoot; then gravity.
inline void carryStep(const World& world, Vec3& position, Vec3& velocity,
                      Real massKg, Real areaSqMeters, Real dragCoefficient,
                      Real dt) {
    const Vec3 wind = windWithStormsAt(world, position);
    const Vec3 rel = wind - velocity;
    const Real speed = rel.length();
    const Real mass = fxMax(massKg, Real::fromRatio(1, 100));
    const Real k = Real::fromRatio(1225, 2000) * dragCoefficient * areaSqMeters / mass;
    const Real blend = fxClamp(k * speed * dt, Real{}, Real::fromInt(1));
    velocity = velocity + rel * blend;
    velocity = velocity + gravityAt(world, position) * dt;
    const Real cap = Real::fromInt(120);
    velocity.x = fxClamp(velocity.x, -cap, cap);
    velocity.y = fxClamp(velocity.y, -cap, cap);
    velocity.z = fxClamp(velocity.z, -cap, cap);
    position = position + velocity * dt;
}
} // namespace tornado_detail

inline bool isTornado(const StormEvent& e) { return e.kind == StormKind::Tornado; }

// Spin-up / decay envelope for the climate tick `tick`; 0 when inactive.
inline Real tornadoEnvelope(const StormEvent& e, const TornadoTrack& t,
                             std::uint64_t tick) {
    if (!stormActive(e, tick)) return Real{};
    if (t.rampTicks == 0) return Real::fromInt(1);
    const std::uint64_t age = tick - e.startTick;
    Real env = Real::fromRatio(std::int64_t(std::min<std::uint64_t>(age + 1, t.rampTicks)),
                                 std::int64_t(t.rampTicks));
    if (e.durationTicks != 0) {
        const std::uint64_t left = std::uint64_t(e.durationTicks) - age; // >= 1 while active
        if (left < t.rampTicks)
            env = fxMin(env, Real::fromRatio(std::int64_t(left), std::int64_t(t.rampTicks)));
    }
    return env;
}

// Pairs a fresh track with its storm: remembers the authored wind as the base
// and keeps drift only for TornadoPathMode::Drift. Call before adding both.
inline void prepareTornado(StormEvent& storm, TornadoTrack& track) {
    storm.kind = StormKind::Tornado;
    track.baseTangential = storm.tangentialWind;
    track.baseUpdraft = storm.updraft;
    track.baseInflow = storm.radialInflow;
    if (track.mode != TornadoPathMode::Drift) storm.driftPerTick = {};
    if (track.rng == 0) track.rng = 1;
}

// Creates a tornado entity at runtime (persistence must have been registered
// with InstallOptions::enableTornadoes for saves/replays to include it).
inline Entity spawnTornado(World& world, StormEvent storm, TornadoTrack track) {
    prepareTornado(storm, track);
    const Entity e = world.create();
    world.add<StormEvent>(e, storm);
    world.add<TornadoTrack>(e, std::move(track));
    return e;
}

// Same, with fire / water / soil behaviour (PhysisTornadoNature.h). Register
// persistence with InstallOptions::enableTornadoes (it covers TornadoNature).
inline Entity spawnTornado(World& world, StormEvent storm, TornadoTrack track,
                           const TornadoNature& nature) {
    const Entity e = spawnTornado(world, std::move(storm), std::move(track));
    TornadoNature n = nature;
    if (n.rng == 0) n.rng = 1;
    world.add<TornadoNature>(e, n);
    if (!world.resourceConst<GroundScourField>()) world.setResource<GroundScourField>(GroundScourField{});
    if (!world.resourceConst<TornadoEmberField>()) world.setResource<TornadoEmberField>(TornadoEmberField{});
    return e;
}

namespace tornado_detail {
inline void moveTornado(const World& world, StormEvent& storm, TornadoTrack& t) {
    const Vec3 before = storm.center;
    if (t.mode == TornadoPathMode::Wander && t.speedPerTick > Real{}) {
        t.heading = wrapTurns(t.heading + signedUnit(t.rng) * t.turnPerTick);
        Vec3 lo = t.boundsMin, hi = t.boundsMax;
        if (!(hi.x > lo.x && hi.z > lo.z)) {
            if (const auto* s = world.resourceConst<State>()) {
                const auto cs = std::int64_t(s->settings.cellSizeMeters);
                lo = {Real::fromInt(std::int64_t(s->settings.originX) * cs), Real{},
                      Real::fromInt(std::int64_t(s->settings.originZ) * cs)};
                hi = {lo.x + Real::fromInt(std::int64_t(s->settings.width) * cs), Real{},
                      lo.z + Real::fromInt(std::int64_t(s->settings.height) * cs)};
            }
        }
        Vec3 next = storm.center;
        next.x = next.x + fxCosTurns(t.heading) * t.speedPerTick;
        next.z = next.z + fxSinTurns(t.heading) * t.speedPerTick;
        if (hi.x > lo.x && hi.z > lo.z) {
            if (next.x < lo.x || next.x > hi.x) {          // reflect off X walls
                t.heading = wrapTurns(Real::fromRatio(1, 2) - t.heading);
                next.x = fxClamp(next.x, lo.x, hi.x);
            }
            if (next.z < lo.z || next.z > hi.z) {          // reflect off Z walls
                t.heading = wrapTurns(-t.heading);
                next.z = fxClamp(next.z, lo.z, hi.z);
            }
        }
        storm.center.x = next.x;
        storm.center.z = next.z;
    } else if (t.mode == TornadoPathMode::Waypoints && t.speedPerTick > Real{} &&
               !t.waypoints.empty()) {
        Real budget = t.speedPerTick;
        for (int guard = 0; guard < 4 && budget > Real{} &&
                            t.nextWaypoint < t.waypoints.size(); ++guard) {
            const Vec3 target = t.waypoints[t.nextWaypoint];
            const Real dist = horizontalDistance(storm.center, target);
            if (dist <= budget) {
                storm.center.x = target.x; storm.center.z = target.z;
                budget -= dist;
                ++t.nextWaypoint;
                if (t.nextWaypoint >= t.waypoints.size() && t.loop) t.nextWaypoint = 0;
            } else {
                storm.center.x = storm.center.x + (target.x - storm.center.x) * budget / dist;
                storm.center.z = storm.center.z + (target.z - storm.center.z) * budget / dist;
                t.heading = wrapTurns(fxAtan2Turns(target.z - before.z, target.x - before.x));
                budget = Real{};
            }
        }
    }
    // Drift mode: advanceStormTracks already applied StormEvent::driftPerTick.
    t.lastMove = storm.center - before;
}

inline void fireEffects(World& world, const StormEvent& storm, const TornadoTrack& t,
                        Real intensity) {
    if ((t.fireSuppression <= Real{} && t.fireFanning <= Real{}) ||
        !world.resourceConst<DisasterState>()) return;
    const auto* state = world.resourceConst<State>();
    if (!state) return;
    const auto cs = std::int64_t(state->settings.cellSizeMeters);
    const Real outer = storm.outerRadiusMeters, core = storm.eyeRadiusMeters;
    const std::int64_t x0 = floorDiv((storm.center.x - outer).floorInt(), cs);
    const std::int64_t x1 = floorDiv((storm.center.x + outer).floorInt(), cs);
    const std::int64_t z0 = floorDiv((storm.center.z - outer).floorInt(), cs);
    const std::int64_t z1 = floorDiv((storm.center.z + outer).floorInt(), cs);
    const std::int64_t gx0 = std::max<std::int64_t>(x0, state->settings.originX);
    const std::int64_t gz0 = std::max<std::int64_t>(z0, state->settings.originZ);
    const std::int64_t gx1 = std::min<std::int64_t>(x1, std::int64_t(state->settings.originX) + state->settings.width - 1);
    const std::int64_t gz1 = std::min<std::int64_t>(z1, std::int64_t(state->settings.originZ) + state->settings.height - 1);
    for (std::int64_t gz = gz0; gz <= gz1; ++gz)
        for (std::int64_t gx = gx0; gx <= gx1; ++gx) {
            const Entity e = cellAt(world, std::int32_t(gx), std::int32_t(gz));
            if (e == kNullEntity) continue;
            auto* hz = world.tryGet<HazardCell>(e);
            if (!hz || hz->fire <= Real{}) continue;
            const Vec3 mid{Real::fromInt(gx * cs) + Real::fromRatio(cs, 2), Real{},
                           Real::fromInt(gz * cs) + Real::fromRatio(cs, 2)};
            // A cell overlaps the core if its centre is within core + half a cell.
            const Real d = horizontalDistance(mid, storm.center);
            const Real half = Real::fromRatio(cs, 2);
            if (d <= core + half) {
                const Real cut = fxClamp(t.fireSuppression * intensity, Real{}, Real::fromInt(1));
                hz->fire = fxClamp(hz->fire - hz->fire * cut, Real{}, Real::fromInt(1));
            } else if (d < outer + half && hz->fuel > Real{}) {
                const Real ring = falloff(d, core + half, outer + half);
                const Real gain = t.fireFanning * intensity * ring;
                hz->fire = fxClamp(hz->fire + hz->fire * gain, Real{}, Real::fromInt(1));
            }
        }
}

// ---------------------------------------------------------------- nature

// Open water depth at a point: host water (NEREID / map water through the
// hook) or the PHYSIS local shallow-flood depth, whichever is deeper.
inline Real waterDepthAt(const World& world, const TornadoHooks& hooks, Vec3 p) {
    Real d{};
    if (hooks.waterDepth) d = fxMax(d, hooks.waterDepth(hooks.user, p.x, p.z));
    const Entity cell = cellAtPosition(world, p);
    if (cell != kNullEntity)
        if (const auto* hz = world.tryGetConst<HazardCell>(cell)) d = fxMax(d, hz->waterDepth);
    return d;
}

// Over water when at least 3 of 5 samples (centre + 4 on the core ring) are.
inline bool vortexOverWater(const World& world, const TornadoHooks& hooks,
                            const StormEvent& storm, const TornadoNature& n) {
    const Real r = storm.eyeRadiusMeters;
    const Vec3 c = storm.center;
    const Vec3 pts[5] = {c, {c.x + r, c.y, c.z}, {c.x - r, c.y, c.z},
                         {c.x, c.y, c.z + r}, {c.x, c.y, c.z - r}};
    int wet = 0;
    for (const Vec3& p : pts)
        if (waterDepthAt(world, hooks, p) >= n.waterThresholdMeters) ++wet;
    return wet >= 3;
}

// Surface factor: classification, vigor loss on the hostile surface, recovery
// on its own, dissipation. Returns the wind scale (vigor x type strength).
inline Real natureSurface(TornadoNature& n, bool overWater) {
    if (!n.classified) {
        n.waterspout = n.kind == TornadoSurfaceKind::Water ||
                       (n.kind == TornadoSurfaceKind::Auto && overWater);
        n.classified = true;
    }
    if (overWater != n.overWater) n.surfaceTicks = 0;
    else if (n.surfaceTicks < 0xffffffffu) ++n.surfaceTicks;
    n.overWater = overWater;
    const bool hostile = n.waterspout ? !overWater : overWater;
    const Real one = Real::fromInt(1);
    if (hostile) n.vigor -= n.waterspout ? n.spoutLandDecayPerTick : n.waterDecayPerTick;
    else n.vigor += n.recoverPerTick;
    n.vigor = fxClamp(n.vigor, Real{}, one);
    if (n.vigor <= Real{}) n.dissipated = true;
    return n.waterspout ? n.vigor * n.spoutStrength : n.vigor;
}

struct NatureCellVisit {
    Entity cell;
    std::int64_t gx, gz;
    Real weight;   // 1 in the core, linear to 0 at the outer ring
    bool core;
};

// PHYSIS grid cells under the vortex (core + ring), row-major order.
inline std::vector<NatureCellVisit> cellsUnder(const World& world, const StormEvent& storm) {
    std::vector<NatureCellVisit> out;
    const auto* state = world.resourceConst<State>();
    if (!state) return out;
    const auto cs = std::int64_t(state->settings.cellSizeMeters);
    const Real outer = storm.outerRadiusMeters, core = storm.eyeRadiusMeters;
    const std::int64_t gx0 = std::max<std::int64_t>(floorDiv((storm.center.x - outer).floorInt(), cs), state->settings.originX);
    const std::int64_t gz0 = std::max<std::int64_t>(floorDiv((storm.center.z - outer).floorInt(), cs), state->settings.originZ);
    const std::int64_t gx1 = std::min<std::int64_t>(floorDiv((storm.center.x + outer).floorInt(), cs),
                                                    std::int64_t(state->settings.originX) + state->settings.width - 1);
    const std::int64_t gz1 = std::min<std::int64_t>(floorDiv((storm.center.z + outer).floorInt(), cs),
                                                    std::int64_t(state->settings.originZ) + state->settings.height - 1);
    const Real half = Real::fromRatio(cs, 2);
    for (std::int64_t gz = gz0; gz <= gz1; ++gz)
        for (std::int64_t gx = gx0; gx <= gx1; ++gx) {
            const Entity e = cellAt(world, std::int32_t(gx), std::int32_t(gz));
            if (e == kNullEntity) continue;
            const Vec3 mid{Real::fromInt(gx * cs) + half, Real{}, Real::fromInt(gz * cs) + half};
            const Real d = horizontalDistance(mid, storm.center);
            if (d >= outer + half) continue;
            const bool inCore = d <= core + half;
            out.push_back({e, gx, gz, inCore ? Real::fromInt(1) : falloff(d, core + half, outer + half), inCore});
        }
    return out;
}

// Fire whirl: draws fire into heat, blows out (scaled by 1 - fireness) or
// fans it, ignites fuel on the path; then updates heat / fireness.
inline std::uint32_t natureFire(World& world, const StormEvent& storm, const TornadoTrack& t,
                                TornadoNature& n, Real intensity) {
    std::uint32_t ignitions = 0;
    const Real one = Real::fromInt(1);
    n.absorbed = Real{};
    const auto* state = world.resourceConst<State>();
    if (n.fire && state && world.resourceConst<DisasterState>() && intensity > Real{}) {
        const auto cs = std::int64_t(state->settings.cellSizeMeters);
        const Real area = Real::fromInt(cs * cs);
        const Real fireness = n.fireness;
        for (const auto& v : cellsUnder(world, storm)) {
            auto* hz = world.tryGet<HazardCell>(v.cell);
            if (!hz) continue;
            // Over water the vortex draws no fire (it is quenched instead).
            if (hz->fire > Real{} && !n.overWater) {
                const Real drawn = fxMin(hz->fire, hz->fire * fxClamp(n.intakePerTick * intensity * v.weight, Real{}, one));
                hz->fire -= drawn;
                n.absorbed += drawn * area;
                if (v.core) {
                    const Real cut = fxClamp(t.fireSuppression * intensity * (one - fireness), Real{}, one);
                    hz->fire = fxClamp(hz->fire - hz->fire * cut, Real{}, one);
                } else if (hz->fuel > Real{}) {
                    const Real gain = t.fireFanning * intensity * v.weight * (one + fireness);
                    hz->fire = fxClamp(hz->fire + hz->fire * gain, Real{}, one);
                }
            }
            // A burning vortex sets fuel on fire on its path (not over water).
            const Real strength = fxClamp(n.igniteStrength * fireness, Real{}, one);
            if (!n.overWater && fireness > Real::fromRatio(1, 50) && hz->fuel > Real{} &&
                hz->waterDepth < n.waterThresholdMeters && hz->fire < strength &&
                n.ignitePerTick > Real{}) {
                const Real chance = n.ignitePerTick * fireness * intensity * v.weight;
                if (unit(n.rng) < chance) { hz->fire = strength; ++ignitions; }
            }
        }
    }
    // Heat balance: drawn fire in, relative decay out, quenched over water.
    Real loss = n.heat * n.heatDecayPerTick;
    if (n.overWater) loss += n.heat * n.quenchPerTick;
    n.heat = fxClamp(n.heat + n.absorbed - loss, Real{}, Real::fromInt(1000000));
    if (n.heat < Real::fromRatio(1, 1000)) n.heat = Real{};
    n.fireness = n.heat > Real{} ? fxClamp(n.heat / (n.heat + fxMax(n.halfHeat, Real::fromRatio(1, 100))),
                                            Real{}, one) : Real{};
    return ignitions;
}

// Scour under the core (land only), soil carried, dropped in a band around it.
inline std::uint32_t natureScour(World& world, const StormEvent& storm, TornadoNature& n,
                                 Real intensity) {
    auto* field = world.resource<GroundScourField>();
    if (!field || field->cellMeters <= 0) return 0;
    const Real one = Real::fromInt(1);
    if (n.overWater) {   // what it carried falls into the water
        n.soil = fxMax(Real{}, n.soil - n.soil * fxClamp(n.depositPerTick * 4, Real{}, one));
        return 0;
    }
    if (intensity <= Real{} || (n.scourPerTick <= Real{} && n.soil <= Real{})) return 0;
    const std::int32_t cm = field->cellMeters;
    const Real area = Real::fromInt(std::int64_t(cm) * cm);
    const Real core = storm.eyeRadiusMeters;
    const Real inner = core / 2, scourEdge = core + core / 2, bandEdge = core * 5 / 2;
    const Real halfCell = Real::fromRatio(cm, 2);
    const auto gx0 = scour_detail::floorDivFixed(storm.center.x - bandEdge, cm);
    const auto gx1 = scour_detail::floorDivFixed(storm.center.x + bandEdge, cm);
    const auto gz0 = scour_detail::floorDivFixed(storm.center.z - bandEdge, cm);
    const auto gz1 = scour_detail::floorDivFixed(storm.center.z + bandEdge, cm);
    if (gx1 - gx0 > 512 || gz1 - gz0 > 512) return 0;   // vortex far larger than the scour grid
    std::vector<ScourChange> removal;
    std::vector<std::pair<std::int32_t, std::int32_t>> band;
    const Real strength = intensity * intensity;
    const bool room = n.soil < n.soilCapacity;
    for (std::int64_t gz = gz0; gz <= gz1; ++gz)
        for (std::int64_t gx = gx0; gx <= gx1; ++gx) {
            const Vec3 mid{Real::fromInt(gx * cm) + halfCell, Real{}, Real::fromInt(gz * cm) + halfCell};
            const Real d = horizontalDistance(mid, storm.center);
            if (d < scourEdge) {
                if (!room || n.scourPerTick <= Real{}) continue;
                // Standing water under the point (puddle / flood) is not scoured.
                const Entity cell = cellAtPosition(world, mid);
                if (cell != kNullEntity)
                    if (const auto* hz = world.tryGetConst<HazardCell>(cell);
                        hz && hz->waterDepth >= n.waterThresholdMeters) continue;
                const Real w = falloff(d, inner, scourEdge);
                const Real depth = n.scourPerTick * strength * w;
                if (depth > Real{}) removal.push_back({std::int32_t(gx), std::int32_t(gz), -depth});
            } else if (d < bandEdge) {
                band.push_back({std::int32_t(gx), std::int32_t(gz)});
            }
        }
    std::uint32_t touched = std::uint32_t(removal.size());
    const Real removed = -applyScour(*field, std::move(removal), n.maxScourMeters);   // m^3, >= 0
    n.soil = fxMin(n.soilCapacity, n.soil + fxMax(Real{}, removed));
    if (!band.empty() && n.soil > Real{} && n.depositPerTick > Real{}) {
        const Real drop = n.soil * fxClamp(n.depositPerTick, Real{}, one);
        const Real each = drop / (area * std::int64_t(band.size()));
        if (each > Real{}) {
            std::vector<ScourChange> deposit;
            deposit.reserve(band.size());
            for (const auto& [x, z] : band) deposit.push_back({x, z, each});
            const Real put = applyScour(*field, std::move(deposit), n.maxScourMeters);
            n.soil = fxMax(Real{}, n.soil - fxMax(Real{}, put));
            touched += std::uint32_t(band.size());
        }
    }
    return touched;
}

// Embers thrown from the fire ring; carried by the vortex wind.
inline void spawnEmbers(World& world, Entity e, const StormEvent& storm, TornadoNature& n,
                        Real intensity, std::uint32_t alive) {
    if (n.emberPerTick <= Real{} || n.maxEmbers == 0 || n.overWater ||
        n.fireness < Real::fromRatio(1, 20) || !world.resourceConst<DisasterState>()) return;
    auto* field = world.resource<TornadoEmberField>();
    if (!field) return;
    n.emberAccumulator = fxMin(n.emberAccumulator + n.emberPerTick * n.fireness * intensity,
                               Real::fromInt(64));
    while (n.emberAccumulator >= Real::fromInt(1) && alive < n.maxEmbers && field->embers.size() < 1024) {
        n.emberAccumulator -= Real::fromInt(1);
        TornadoEmber p;
        p.id = field->nextId++;
        if (field->nextId == 0) field->nextId = 1;
        p.owner = e;
        const Real angle = unit(n.rng);
        const Real r = storm.eyeRadiusMeters * (Real::fromInt(1) + unit(n.rng));
        p.position = storm.center;
        p.position.x = p.position.x + fxCosTurns(angle) * r;
        p.position.z = p.position.z + fxSinTurns(angle) * r;
        p.position.y = groundAt(world, p.position, storm.center.y) + storm.eyeRadiusMeters * 2 +
                       unit(n.rng) * storm.eyeRadiusMeters * 4;
        p.velocity = windWithStormsAt(world, p.position) * Real::fromRatio(1, 2);
        p.lifeTicks = n.emberLifeTicks;
        field->embers.push_back(p);
        ++alive;
    }
}
} // namespace tornado_detail

// The tornado pass. Runs once per committed PHYSIS tick, after the climate /
// storm / disaster update (install() registers it as "physis.tornadoes").
inline TornadoTickStats advanceTornadoes(World& world, const TornadoHooks& hooks = {}) {
    using namespace tornado_detail;
    TornadoTickStats stats;
    const auto* state = world.resourceConst<State>();
    if (!state) return stats;
    const std::uint64_t now = state->tick;          // next climate tick to run
    const Real dt = hooks.secondsPerTick > Real{} ? hooks.secondsPerTick
                                                    : Real::fromRatio(1, 20);
    // Stable order: entity index, never pool (dense) order.
    std::vector<Entity> tornadoes;
    world.eachExistingConst<TornadoTrack>([&](Entity e, const TornadoTrack&) {
        if (const auto* s = world.tryGetConst<StormEvent>(e); s && isTornado(*s))
            tornadoes.push_back(e);
    });
    std::sort(tornadoes.begin(), tornadoes.end(),
              [](Entity a, Entity b) { return a.packed() < b.packed(); });

    // 1) Debris already in the air (last tick's wind field).
    auto* field = world.resource<TornadoDebrisField>();
    std::vector<std::pair<Entity, std::uint32_t>> alive; // owner -> count
    if (field) {
        std::vector<TornadoDebrisPiece> kept;
        kept.reserve(field->pieces.size());
        for (auto p : field->pieces) {
            ++p.ageTicks;
            if (p.airborne) {
                carryStep(world, p.position, p.velocity, p.massKg, p.areaSqMeters,
                          Real::fromInt(1), dt);
                const Real ground = groundAt(world, p.position, Real{});
                if (p.position.y <= ground) {
                    p.position.y = ground;
                    p.velocity = {};
                    p.airborne = false;
                }
            } else {
                // Resting pieces can be picked up again by strong updraft.
                const Vec3 w = windWithStormsAt(world, p.position + Vec3{Real{}, Real::fromInt(1), Real{}});
                if (w.y > Real::fromInt(6)) { p.airborne = true; p.restTicks = 0; }
                else ++p.restTicks;
            }
            if (p.ageTicks >= p.lifeTicks || p.restTicks > 60) continue;
            auto it = std::find_if(alive.begin(), alive.end(),
                                   [&](const auto& a) { return a.first == p.owner; });
            if (it == alive.end()) alive.push_back({p.owner, 1}); else ++it->second;
            kept.push_back(p);
        }
        field->pieces = std::move(kept);
    }

    // 1b) Embers of fire whirls: carried, burn out in the air, ignite fuel
    // where they land (chance from the owner's TornadoNature, own RNG).
    std::vector<std::pair<Entity, std::uint32_t>> embersAlive;
    if (auto* embers = world.resource<TornadoEmberField>(); embers && !embers->embers.empty()) {
        std::vector<TornadoEmber> kept;
        kept.reserve(embers->embers.size());
        for (auto p : embers->embers) {
            ++p.ageTicks;
            carryStep(world, p.position, p.velocity, Real::fromRatio(1, 20), Real::fromRatio(1, 100),
                      Real::fromInt(1), dt);
            const Real ground = groundAt(world, p.position, Real{});
            if (p.position.y <= ground) {
                auto* owner = world.tryGet<TornadoNature>(p.owner);
                const Entity cell = cellAtPosition(world, p.position);
                auto* hz = cell != kNullEntity ? world.tryGet<HazardCell>(cell) : nullptr;
                if (owner && hz && hz->fuel > Real{} && hz->fire < Real::fromRatio(1, 2) &&
                    waterDepthAt(world, hooks, p.position) < owner->waterThresholdMeters &&
                    world.resourceConst<DisasterState>() && unit(owner->rng) < owner->emberIgnite) {
                    hz->fire = Real::fromRatio(1, 2);
                    ++embers->ignitions;
                    ++stats.ignitions;
                }
                continue;   // landed: gone
            }
            if (p.ageTicks >= p.lifeTicks) continue;   // burned out in the air
            auto it = std::find_if(embersAlive.begin(), embersAlive.end(),
                                   [&](const auto& a) { return a.first == p.owner; });
            if (it == embersAlive.end()) embersAlive.push_back({p.owner, 1}); else ++it->second;
            kept.push_back(p);
        }
        embers->embers = std::move(kept);
    }

    // 2) Each tornado: life envelope, effects at the current centre, move.
    std::vector<std::pair<Entity, Real>> hits;
    for (const Entity e : tornadoes) {
        auto* storm = world.tryGet<StormEvent>(e);
        auto* track = world.tryGet<TornadoTrack>(e);
        if (!storm || !track) continue;
        Real intensity = tornadoEnvelope(*storm, *track, now);
        auto* nature = world.tryGet<TornadoNature>(e);
        if (nature) {
            if (nature->dissipated) intensity = Real{};
            else if (intensity > Real{}) {
                const bool wet = vortexOverWater(world, hooks, *storm, *nature);
                const Real env = intensity;
                intensity = env * natureSurface(*nature, wet);
                nature->spray = wet ? fxClamp(env * nature->vigor, Real{}, Real::fromInt(1)) : Real{};
                if (nature->dissipated) { intensity = Real{}; storm->enabled = false; }
            }
            if (intensity <= Real{}) nature->spray = Real{};
        }
        track->intensity = intensity;
        storm->tangentialWind = track->baseTangential * intensity;
        storm->updraft = track->baseUpdraft * intensity;
        storm->radialInflow = track->baseInflow * intensity;
        if (intensity <= Real{}) {
            track->lastMove = {};
            if (nature) (void)natureFire(world, *storm, *track, *nature, Real{});   // heat decays
            continue;
        }
        ++stats.active;

        if (nature) {
            stats.ignitions += natureFire(world, *storm, *track, *nature, intensity);
            stats.scoured += natureScour(world, *storm, *nature, intensity);
            std::uint32_t mine = 0;
            for (const auto& a : embersAlive) if (a.first == e) mine = a.second;
            spawnEmbers(world, e, *storm, *nature, intensity, mine);
        } else {
            fireEffects(world, *storm, *track, intensity);
        }

        // Debris torn up inside the core.
        if (track->maxDebris > 0 && track->debrisPerTick > Real{}) {
            if (!field) {
                world.setResource<TornadoDebrisField>(TornadoDebrisField{});
                field = world.resource<TornadoDebrisField>();
                storm = world.tryGet<StormEvent>(e);
                track = world.tryGet<TornadoTrack>(e);
            }
            track->debrisAccumulator = fxMin(track->debrisAccumulator +
                track->debrisPerTick * intensity, Real::fromInt(64));
            std::uint32_t count = 0;
            for (const auto& a : alive) if (a.first == e) count = a.second;
            while (track->debrisAccumulator >= Real::fromInt(1) && count < track->maxDebris &&
                   field->pieces.size() < 4096) {
                track->debrisAccumulator -= Real::fromInt(1);
                TornadoDebrisPiece p;
                p.id = field->nextId++;
                if (field->nextId == 0) field->nextId = 1;
                p.owner = e;
                const Real angle = unit(track->rng);
                const Real r = storm->eyeRadiusMeters * (Real::fromRatio(1, 4) +
                                unit(track->rng) * Real::fromRatio(3, 4));
                p.position = storm->center;
                p.position.x = p.position.x + fxCosTurns(angle) * r;
                p.position.z = p.position.z + fxSinTurns(angle) * r;
                p.position.y = groundAt(world, p.position, storm->center.y) + Real::fromRatio(1, 2);
                const Real scale = Real::fromRatio(1, 2) + unit(track->rng);
                p.massKg = track->debrisMassKg * scale;
                p.areaSqMeters = track->debrisAreaSqMeters;
                p.lifeTicks = track->debrisLifeTicks;
                p.velocity = windWithStormsAt(world, p.position) * Real::fromRatio(1, 2);
                p.velocity.y = p.velocity.y + Real::fromInt(3);
                field->pieces.push_back(p);
                ++count;
            }
        }

        // Damage to host entities near the core.
        if (hooks.damage && track->damagePerTick > Real{}) {
            const Real core = storm->eyeRadiusMeters;
            const Real reach = track->damageRadiusMeters > Real{} ?
                fxMax(track->damageRadiusMeters, core) : core * 2;
            world.eachExistingConst<Transform>([&](Entity target, const Transform& tr) {
                if (fxAbs(tr.pos.x - storm->center.x) > reach ||
                    fxAbs(tr.pos.z - storm->center.z) > reach) return;
                if (world.tryGetConst<StormEvent>(target)) return;
                const Real w = falloff(horizontalDistance(tr.pos, storm->center), core, reach);
                const Real amount = track->damagePerTick * intensity * w;
                if (amount > Real{}) hits.push_back({target, amount});
            });
            std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
                return a.first.packed() < b.first.packed();
            });
            for (const auto& [target, amount] : hits) hooks.damage(hooks.user, target, amount, e);
            stats.damaged += std::uint32_t(hits.size());
            hits.clear();
            // The callback may have changed pools: re-fetch our components.
            storm = world.tryGet<StormEvent>(e);
            track = world.tryGet<TornadoTrack>(e);
            if (!storm || !track) continue;
        }

        // Heat of a fire whirl: burns host entities within the outer ring.
        nature = world.tryGet<TornadoNature>(e);
        if (hooks.damage && nature && nature->heatDamagePerTick > Real{} &&
            nature->fireness > Real::fromRatio(1, 50)) {
            const Real core = storm->eyeRadiusMeters, reach = storm->outerRadiusMeters;
            const Real scale = nature->heatDamagePerTick * nature->fireness * intensity;
            world.eachExistingConst<Transform>([&](Entity target, const Transform& tr) {
                if (fxAbs(tr.pos.x - storm->center.x) > reach ||
                    fxAbs(tr.pos.z - storm->center.z) > reach) return;
                if (world.tryGetConst<StormEvent>(target)) return;
                const Real amount = scale * falloff(horizontalDistance(tr.pos, storm->center), core, reach);
                if (amount > Real{}) hits.push_back({target, amount});
            });
            std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
                return a.first.packed() < b.first.packed();
            });
            for (const auto& [target, amount] : hits) hooks.damage(hooks.user, target, amount, e);
            stats.damaged += std::uint32_t(hits.size());
            hits.clear();
            storm = world.tryGet<StormEvent>(e);
            track = world.tryGet<TornadoTrack>(e);
            if (!storm || !track) continue;
        }

        moveTornado(world, *storm, *track);
    }

    // 3) Opt-in host objects carried by the (now updated) wind.
    std::vector<Entity> carriables;
    world.eachExistingConst<NatureCarriable>([&](Entity e, const NatureCarriable& c) {
        if (c.enabled && world.tryGetConst<Transform>(e)) carriables.push_back(e);
    });
    std::sort(carriables.begin(), carriables.end(),
              [](Entity a, Entity b) { return a.packed() < b.packed(); });
    for (const Entity e : carriables) {
        auto* c = world.tryGet<NatureCarriable>(e);
        auto* tr = world.tryGet<Transform>(e);
        if (!c || !tr) continue;
        if (!c->airborne) {
            const Vec3 w = windWithStormsAt(world, tr->pos + Vec3{Real{}, Real::fromInt(1), Real{}});
            const Real hx = fxAbs(w.x), hz = fxAbs(w.z);
            if (hx < c->liftWindSpeed && hz < c->liftWindSpeed &&
                fxSqrt(w.x * w.x + w.z * w.z) < c->liftWindSpeed) continue;
            c->airborne = true;
            c->groundY = tr->pos.y;
            c->airborneTicks = 0;
            c->velocity = {Real{}, Real::fromInt(2), Real{}};
        }
        Vec3 p = tr->pos;
        carryStep(world, p, c->velocity, c->massKg, c->areaSqMeters, c->dragCoefficient, dt);
        ++c->airborneTicks;
        const Real ground = fxMax(groundAt(world, p, c->groundY), c->groundY);
        if (p.y <= ground || c->airborneTicks > 2400) {
            p.y = ground;
            c->velocity = {};
            c->airborne = false;
        } else {
            ++stats.carried;
        }
        tr->pos = p;
    }
    if (field) stats.debris = std::uint32_t(field->pieces.size());
    if (const auto* embers = world.resourceConst<TornadoEmberField>())
        stats.embers = std::uint32_t(embers->embers.size());
    return stats;
}

} // namespace aiverse::physis
