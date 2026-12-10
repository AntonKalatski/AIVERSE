#pragma once
#include "engine/physics/Scene.h"
#include "engine/physics/StaticBoxBatch.h"

namespace aiverse::physics {
// Adapter to the existing optional AIVERSE::physics target; creates one
// static Box3D body per box, not a single multi-shape body. No new world.
struct StaticBoxSceneBackend {
    Scene& scene;
    std::size_t bodyCount() const { return scene.bodyCount(); }
    std::size_t maxBodies() const { return scene.maxBodies(); }
    BodyHandle createStatic(const StaticBoxBody& box,std::uint32_t ownerToken) {
        BodyDesc d;
        d.motion=Motion::Static; d.shape=ShapeKind::Box;
        d.position={box.position[0],box.position[1],box.position[2]};
        d.size={box.size[0],box.size[1],box.size[2]};
        d.rotation={{box.rotation[0],box.rotation[1],box.rotation[2]},box.rotation[3]};
        d.userData=ownerToken;
        return scene.create(d);
    }
    bool destroy(BodyHandle h) { return scene.destroy(h); }
};
using StaticBoxSceneBatch=StaticBoxBatch<StaticBoxSceneBackend>;
} // namespace aiverse::physics
