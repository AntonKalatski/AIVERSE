// Splat scans in the game client (docs/splats.md, stage G5): every entity with a SplatScene component is drawn
// through one SplatRenderer. Scans are read and decoded off the frame thread (in the frame on the web), uploaded
// once per entity (an extra first-page upload for large stored scans), and drawn each frame between Renderer3D::beginScene and render.
//
// ECS only: the per-entity GPU state lives in components of a presentation World owned here (never in the
// simulation World, whose pools rollback snapshots copy, and never in a map keyed by entity). Three systems with
// declared access run each frame over it: retire (drop draws whose scene entity is gone or changed), spawn (one
// presentation entity per SplatScene) and draw (upload once, then draw with the entity frame).
#pragma once
#include "engine/render/splat/SplatImport.h"
#include "engine/render/splat/SplatRenderer3D.h"
#include "engine/core/ECS.h"
#include "engine/sim/SystemAccess.h"

#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace aiverse::game { struct SceneObject; }

namespace aiverse::client {

// Presentation components (client World only; not persistent, not hashed).
struct SplatViewSource {
    Entity scene;        // simulation entity carrying the SplatScene
    std::string path;    // scan the GPU state below was built from
};
struct SplatViewGpu {
    render::splat::SplatDrawInstance draw;
    bool uploaded = false;
};

class ClientSplats {
public:
    // After beginScene, before render. `world` is only read. `objects`: this frame's scene objects (entity transforms).
    void update(const World& world, const std::vector<game::SceneObject>& objects, render::Renderer3D& r,
                gfx::Device* device);
    void shutdown();
    size_t loadedCount() const { return view_.countExisting<SplatViewSource>(); }

    // Declared access of the three presentation systems (reads of the simulation World are listed as reads).
    static const SystemAccess& retireAccess();
    static const SystemAccess& spawnAccess();
    static const SystemAccess& drawAccess();

private:
    // Decoded scans by content path: an asset cache shared by every entity that shows the same scan.
    struct Asset {
        std::shared_future<std::shared_ptr<const render::splat::SplatImportResult>> pending, preview;
        std::shared_ptr<const render::splat::SplatImportResult> result;
        bool reported = false;
    };
    Asset& asset(const std::string& path);
    template <class Fn> void runSystem(const SystemAccess& access, Fn&& fn);
    void retireSystem(const World& world);
    void spawnSystem(const World& world);
    void drawSystem(const World& world, const std::vector<game::SceneObject>& objects, render::Renderer3D& r);
    void releaseAll();

    World view_;
    render::splat::SplatRenderer renderer_;
    gfx::Device* device_ = nullptr;
    bool initFailed_ = false;
    [[maybe_unused]] bool auditReported_ = false;  // read only by the debug access audit (NDEBUG builds skip it)
    std::unordered_map<std::string, Asset> assets_;
};

} // namespace aiverse::client
