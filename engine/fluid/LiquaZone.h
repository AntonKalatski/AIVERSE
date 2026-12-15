#pragma once
// LIQUA particle zone: particles only in a cylinder around a point (the camera, a boat, a swimmer), the rest of the
// water stays NEREID's heightfield surface. Each tick the zone
//   - finds its water: the NEREID body covering its centre (highest priority) or its own `level`;
//   - gives back the particles that left it (radius + margin, or far below its floor) and counts them;
//   - fills the lattice cells that entered it (below the surface, above the zone floor and the ground) with liquid
//     at rest;
//   - moves the solver's zone boundary (Liqua.h: floor and side act as water at rest outside), so the particles
//     inside behave like part of the larger body.
// The volume must be open ("bounds": "open"). NEREID hand-over (LiquaNereid.h) skips volumes with a zone: the zone
// itself gives the volume back. Everything here is deterministic (fixed lattice, fixed loop order), so a zone that
// follows an entity is fine in lockstep; a zone that follows the local camera must live in a view-only world
// (GameLiquids.h does that for "follow": "camera").
#include "LiquaEcs.h"
#include "engine/sim/Simulation.h"
#include "engine/world/nereid/NereidWater.h"

namespace aiverse::fluid {

template <class S>
struct BasicLiquaZone {
    Entity volume = kNullEntity;
    Entity water = kNullEntity;    // one NEREID body; kNullEntity = the highest-priority body covering the centre
    Entity follow = kNullEntity;   // entity with a WorldTransform the zone follows; kNullEntity = `center`
    BasicVec3<S> center{};         // world metres (y unused)
    S radius = S::fromInt(4);
    S depth = S::fromInt(2);       // metres of water below the surface that become particles
    S margin = S::fromRatio(1, 2); // metres past the radius before splashes are given back
    bool hasLevel = false;         // no NEREID body covers the centre: use `level` as the surface
    S level{};
    bool enabled = true;
    // state
    bool placed = false;           // the lattice was filled around placedCenter for placedTop/placedBottom
    BasicVec3<S> placedCenter{};
    S placedTop{}, placedBottom{};
    uint64_t spawned = 0, returned = 0;
};
using LiquaZone = BasicLiquaZone<Real>;

template <class S>
struct BasicLiquaZoneWater { bool found = false; S top{}, bottom{}; };
using LiquaZoneWater = BasicLiquaZoneWater<Real>;

// A zone's water from a surface (top) and floor (bottom), the floor raised to the zone's depth below the surface.
template <class S>
inline BasicLiquaZoneWater<S> liquaZoneWaterAt(const BasicLiquaZone<S>& z, bool found, S top, S bottom) {
    BasicLiquaZoneWater<S> w;
    if (!found && z.hasLevel) { found = true; top = z.level; bottom = z.level - z.depth; }
    if (!found) return w;
    w.found = true; w.top = top; w.bottom = bottom < top - z.depth ? top - z.depth : bottom;
    return w;
}

// The zone's water at a world point: the given body, else the highest-priority enabled body covering it, else the
// zone's own level (the floor then is the zone's depth below it).
inline LiquaZoneWater liquaZoneWater(const World* world, const LiquaZone& z, const Vec3& at) {
    LiquaZoneWater w;
    if (world) {
        const lib::nereid::WaterBodyComponent* best = nullptr;
        auto consider = [&](const lib::nereid::WaterBodyComponent& b) {
            if (!lib::nereid::validWaterBody(b) || !lib::nereid::coversXZ(b, at)) return;
            if (!best || best->priority < b.priority) best = &b;
        };
        if (z.water != kNullEntity) {
            if (const auto* b = world->tryGetConst<lib::nereid::WaterBodyComponent>(z.water)) consider(*b);
        } else {
            world->eachExistingConst<lib::nereid::WaterBodyComponent>(
                [&](Entity, const lib::nereid::WaterBodyComponent& b) { consider(b); });
        }
        if (best) return liquaZoneWaterAt(z, true, best->surfaceY, best->bottomY);
    }
    return liquaZoneWaterAt(z, false, Real{}, Real{});
}

struct LiquaZoneStep { uint32_t spawned = 0, returned = 0; };

// One zone update around `center` (world metres). Call once per tick after the volume's step.
template <class S>
inline LiquaZoneStep liquaZoneUpdate(BasicLiquaSolver<S>& s, BasicLiquaZone<S>& z, const BasicVec3<S>& center,
                                     const BasicLiquaZoneWater<S>& water) {
    using Real = S;
    using Vec3 = BasicVec3<S>;
    LiquaZoneStep out;
    if (!s.configured() || !s.params().open) return out;
    const auto& p = s.params();
    if (!z.enabled || !water.found || !(water.bottom < water.top)) {   // no water here: give everything back
        out.returned = s.drainIf([](const Vec3&) { return true; });
        s.setZone(false, p.zoneX, p.zoneZ, p.zoneRadius, p.zoneTop, p.zoneBottom);
        z.placed = false;
        z.returned += out.returned;
        return out;
    }
    const Real half = Real::fromRatio(1, 2);
    const Real d = p.spacing * p.h;                       // lattice step, metres
    // below the rim (surface + h) the zone's side holds the water: what is past it was left behind by a move (the
    // solver would push it back in); above the rim splashes may fly up to the margin
    const Real rim = water.top + p.h, floorY = water.bottom - p.h * Real::fromInt(2);
    // the solver clamps the particles below the rim to radius - particleRadius; past that (plus rounding) means the
    // zone moved away from them
    const Real wet = z.radius - p.particleRadius * p.h + p.h / Real::fromInt(64), dry = z.radius + (z.margin < d ? d : z.margin);
    const Real wet2 = wet * wet, dry2 = dry * dry;
    out.returned = s.drainIf([&](const Vec3& w) {
        const Real dx = w.x - center.x, dz = w.z - center.z, r2 = dx * dx + dz * dz;
        return (w.y < rim ? wet2 : dry2) < r2 || w.y < floorY;
    });
    // the water changed under the zone (another body, another level): start over from a full zone
    if (z.placed && (z.placedTop != water.top || z.placedBottom != water.bottom)) {
        out.returned += s.drainIf([](const Vec3&) { return true; });
        z.placed = false;
    }
    const Real inner = z.radius - d * half;               // lattice cells inside this distance are in the zone
    const Real inner2 = inner * inner;
    auto inZone = [&](Real x, Real zc, const Vec3& c) {
        const Real dx = x - c.x, dz = zc - c.z;
        return dx * dx + dz * dz < inner2;
    };
    const Real invD = Real::fromInt(1) / d, invH = Real::fromInt(1) / p.h;
    const int64_t x0 = ((center.x - z.radius) * invD).floorInt() - 1, x1 = ((center.x + z.radius) * invD).floorInt() + 1;
    const int64_t z0 = ((center.z - z.radius) * invD).floorInt() - 1, z1 = ((center.z + z.radius) * invD).floorInt() + 1;
    for (int64_t iz = z0; iz <= z1; ++iz) {
        const Real pz = (Real::fromInt(iz) + half) * d;
        for (int64_t ix = x0; ix <= x1; ++ix) {
            const Real px = (Real::fromInt(ix) + half) * d;
            if (!inZone(px, pz, center) || (z.placed && inZone(px, pz, z.placedCenter))) continue;
            for (Real py = water.bottom + d * half; py < water.top; py = py + d) {
                Vec3 k = (Vec3{px, py, pz} - p.boxLo) * invH;
                Real dist; Vec3 n;
                if (s.sampleSdf(k, dist, n) && dist < p.particleRadius) continue;   // inside the ground
                if (!s.addParticle({px, py, pz}, {}, 0)) return out;
                ++out.spawned;
            }
        }
    }
    s.setZone(true, center.x, center.z, z.radius, rim, water.bottom);
    z.placed = true;
    z.placedCenter = center;
    z.placedTop = water.top;
    z.placedBottom = water.bottom;
    z.spawned += out.spawned;
    z.returned += out.returned;
    return out;
}

// Once per tick after liqua.step: every enabled zone around its followed entity or its centre.
inline void stepZones(World& world) {
    world.eachExisting<LiquaZone>([&](Entity, LiquaZone& z) {
        LiquaVolume* vol = world.tryGet<LiquaVolume>(z.volume);
        if (!vol || !vol->enabled) return;
        Vec3 c = z.center;
        if (z.follow != kNullEntity)
            if (const auto* t = world.tryGetConst<WorldTransform>(z.follow)) c = t->position;
        z.center = c;
        liquaZoneUpdate(vol->solver, z, c, liquaZoneWater(&world, z, c));
    });
}

inline bool liquaVolumeHasZone(const World& world, Entity volume) {
    bool any = false;
    world.eachExistingConst<LiquaZone>([&](Entity, const LiquaZone& z) { any = any || (z.enabled && z.volume == volume); });
    return any;
}

inline void io(Archive& a, LiquaZone& z) {
    a(z.volume, z.water, z.follow, z.center, z.radius, z.depth, z.margin, z.hasLevel, z.level, z.enabled);
    a(z.placed, z.placedCenter, z.placedTop, z.placedBottom, z.spawned, z.returned);
}

// Opt-in: after install() (and after the NEREID water persistence when the zone reads NEREID bodies).
inline void installZones(Simulation& sim) {
    sim.registerPersistentComponent<LiquaZone>("liqua.zone", 1);
    // Reads the NEREID bodies and followed transforms; changes only the zone and its volume (particles are solver
    // data inside LiquaVolume, no entity is created or removed).
    sim.addSystem(SystemAccess::named("liqua.zone")
                      .read<lib::nereid::WaterBodyComponent, WorldTransform>()
                      .write<LiquaZone, LiquaVolume>()
                      .stage("simulation.fluid"),
                  [](Simulation& s) { stepZones(s.world()); });
}

} // namespace aiverse::fluid
