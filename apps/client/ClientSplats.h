// Splat scans in the game client (docs/splats.md, stage G5): every entity with a SplatScene component is drawn
// through one SplatRenderer. Scans are read and decoded off the frame thread (in the frame on the web), uploaded
// once per entity, and drawn each frame between Renderer3D::beginScene and render.
#pragma once
#include "engine/render/splat/SplatImport.h"
#include "engine/render/splat/SplatRenderer3D.h"
#include "engine/core/ECS.h"

#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace aiverse::game { struct SceneObject; }

namespace aiverse::client {

class ClientSplats {
public:
    // After beginScene, before render. `objects`: this frame's scene objects (entity transforms).
    void update(World& world, const std::vector<game::SceneObject>& objects, render::Renderer3D& r, gfx::Device* device);
    void shutdown();
    size_t loadedCount() const { return entities_.size(); }

private:
    struct Asset {
        std::shared_future<std::shared_ptr<const render::splat::SplatImportResult>> pending;
        std::shared_ptr<const render::splat::SplatImportResult> result;
        bool reported = false;
    };
    struct Instance {
        std::string path;
        render::splat::SplatDrawInstance draw;
        bool uploaded = false;
    };
    Asset& asset(const std::string& path);
    render::splat::SplatRenderer renderer_;
    gfx::Device* device_ = nullptr;
    bool initFailed_ = false;
    std::unordered_map<std::string, Asset> assets_;
    std::unordered_map<uint64_t, Instance> entities_;
};

} // namespace aiverse::client
