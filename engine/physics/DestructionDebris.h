#pragma once
// SHATTER D4 float-mode bridge: Box3D (physics::Scene) moves SHATTER debris bodies marked external
// (destruction::DebrisSettings::external, honoured only in the float numeric mode). SHATTER keeps the islands,
// budget and lifetime; Box3D owns contacts between bodies, with the static world and with the ground. One rigid-body
// solver: SHATTER never integrates an external body itself.
//
// Host order per tick: sim.step() (SHATTER spawns bodies) -> bridge.sync(world, scene) -> scene.step() ->
// bridge.writeBack(world, scene). In the deterministic mode externalDebris() is always empty and the bridge does
// nothing; gameplay debris stays on the integer integrator (engine/destruction/Debris.h).
//
// GPU-TWIN: exempt — I/O glue between two owners: body creation and pose copies, O(bodies) per tick; the motion is
// Box3D's (float physics owner) and the deterministic integrator has its own twin (destruction.debris).
#include "engine/destruction/Destruction.h"
#include "engine/physics/Scene.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace aiverse::physics {

// Numeric-mode independent core (testable in either build): one external body as plain data.
struct DebrisBodyDesc {
    std::uint64_t id = 0;        // packed debris entity
    b3Vec3 centre{0, 0, 0};      // metres
    b3Vec3 half{0.5f, 0.5f, 0.5f};
    float mass = 1;              // SHATTER load units; density keeps 1 unit per m^3 * densityPerUnit
};
struct DebrisPose {
    std::uint64_t id = 0;
    b3Vec3 centre{0, 0, 0};
    b3Quat rotation = b3Quat_identity;
    bool resting = false;
};

class DestructionDebrisBridge {
    std::map<std::uint64_t, BodyHandle> bodies_;

public:
    float densityPerUnit = 1000;  // kg per load unit per m^3 of the island's box
    float friction = 0.6f, restitution = 0.1f;

    // Creates Box3D bodies for new ids, destroys bodies whose id is gone. `live` sorted by id.
    void syncBodies(Scene& scene, const std::vector<DebrisBodyDesc>& live) {
        std::map<std::uint64_t, const DebrisBodyDesc*> want;
        for (const auto& d : live) want.emplace(d.id, &d);
        for (auto it = bodies_.begin(); it != bodies_.end();) {
            if (!want.count(it->first)) {
                scene.destroy(it->second);
                it = bodies_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& [id, d] : want) {
            if (bodies_.count(id)) continue;
            BodyDesc b;
            b.motion = Motion::Dynamic;
            b.shape = ShapeKind::Box;
            b.size = {2 * d->half.x, 2 * d->half.y, 2 * d->half.z};
            b.position = d->centre;
            const float volume = std::max(1e-6f, b.size.x * b.size.y * b.size.z);
            b.density = std::max(1.f, densityPerUnit * d->mass / std::max(1.f, volume));
            b.friction = friction;
            b.restitution = restitution;
            const BodyHandle h = scene.create(b);
            if (h != kNoBody) bodies_.emplace(id, h);
        }
    }
    std::vector<DebrisPose> poses(const Scene& scene) const {
        std::vector<DebrisPose> out;
        for (const auto& [id, h] : bodies_)
            if (scene.valid(h)) out.push_back({id, scene.position(h), scene.rotation(h), !scene.awake(h)});
        return out;
    }
    std::size_t bodyCount() const { return bodies_.size(); }

    // ECS glue: SHATTER's external debris -> Box3D bodies.
    void sync(const World& world, Scene& scene) {
        std::vector<DebrisBodyDesc> live;
        for (const Entity e : destruction::externalDebris(world)) {
            const auto& b = *world.tryGetConst<destruction::DebrisBody>(e);
            DebrisBodyDesc d;
            d.id = e.packed();
            d.centre = {b.state.pos[0] / 256.f, b.state.pos[1] / 256.f, b.state.pos[2] / 256.f};
            d.half = {std::max(1, b.state.half[0]) / 256.f, std::max(1, b.state.half[1]) / 256.f, std::max(1, b.state.half[2]) / 256.f};
            d.mass = static_cast<float>(b.mass);
            live.push_back(d);
        }
        syncBodies(scene, live);
    }
    // Box3D poses -> SHATTER (after scene.step()).
    void writeBack(World& world, const Scene& scene) {
#if !AIVERSE_NUMERIC_FLOAT
        (void)world;
        (void)scene;  // deterministic mode: no external bodies exist (externalDebrisAllowed() is false)
#else
        for (const auto& p : poses(scene)) {
            const Entity e = Entity::fromPacked(p.id);
            const Vec3 c{Real::fromDouble(p.centre.x), Real::fromDouble(p.centre.y), Real::fromDouble(p.centre.z)};
            destruction::setDebrisPose(world, e, c,
                                       {Real::fromDouble(p.rotation.v.x), Real::fromDouble(p.rotation.v.y),
                                        Real::fromDouble(p.rotation.v.z), Real::fromDouble(p.rotation.s)},
                                       p.resting);
        }
#endif
    }
};

}  // namespace aiverse::physics
