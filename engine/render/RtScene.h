// RtScene: the hardware ray tracing scene of one Renderer3D (RT reflections stages 1-2).
// Every frame it turns geometry SOURCES into TLAS instances. Sources are independent of what the
// camera rasterizes (reflections hit what is off screen):
//   * every rigid primitive submitted with Renderer3D::drawModel, taken BEFORE frustum, shadow,
//     BSP and size culling, and every drawMesh,
//   * persistent objects registered once with Renderer3D::registerRayTracingModel / Mesh,
//   * geometry from custom renderers via Renderer3D::addRayTracingSource (terrain, voxel chunks).
// Selection: sources whose world bounds come within RtSceneSettings::rayDistance (default 64 m)
// of the viewer, or the whole scene when it fits maxInstances; over budget the nearest win.
// BLAS are cached per mesh (owner + geometry revision + buffers + index range) and are never
// rebuilt while the mesh is unchanged; unused BLAS are evicted after a number of frames and
// retired through the GPU completion fence. The TLAS is refit when only transforms changed,
// rebuilt when the instance/BLAS list changed, and not touched when nothing changed.
//
// Opt-in: Renderer3D::setRayTracingScene(true). Off = no object, no allocation, no GPU work.
// Game-independent: no game or module checks anywhere in this layer.
//
// ---- Contract with rt/materials (RtInstanceTable) and the reflection passes ----
//   * instances() lists the TLAS instances in TLAS order = ascending userId. userId is a STABLE
//     row of RtInstanceTable: an object keeps its userId while it stays selected; a released
//     userId is reused (lowest first) by a newly selected object. Rows without an instance may
//     exist (table size = stats().tableSize). userId is the TLAS instance's Vulkan
//     instanceCustomIndex / Metal userID; shaders read it with
//     rayQueryGetIntersectionInstanceCustomIndexEXT / intersection_result::user_instance_id.
//     The instance position (rayQueryGetIntersectionInstanceIdEXT / ::instance_id) is NOT the
//     userId once rows have holes: always use the custom index.
//   * objectId is stable across frames while the render object exists (ModelDraw::persistentId /
//     registered id, mixed with node and primitive; else derived from model, node, primitive and
//     submission order): use it for history. Duplicate objectIds in one frame are traced once.
//   * mask bits: gfx::kAccelMaskOpaque (bit0), kAccelMaskTransparent (bit1),
//     kAccelMaskAlphaTested (bit2). Alpha-tested geometry is built non-opaque.
//   * materialIndex / owner / primitive identify the material source (Model material index of
//     the drawn Primitive after node/variant overrides). The table must be rebuilt whenever
//     tableRevision() changes.
//   * Deforming geometry (skinning, morphs, baked animation, VIVID compute vertex streams):
//     RtSourceItem::deforming. The BLAS belongs to the object (not to the mesh), is built with
//     kAccelAllowUpdate from the pose buffer in geometry.vertexBuffer and refit in place when the
//     pose changed. Before every build / refit RtScene calls the pose updater (setPoseUpdater),
//     which writes the current pose into that buffer (Renderer3D: RtDeform compute pass), so the
//     BLAS and the vertices read by hit shading are always the same pose. Refits are budgeted
//     (maxBlasRefitsPerFrame, nearest / longest-waiting first, far objects at a lower rate) and
//     the BLAS is rebuilt after rebuildAfterRefits refits (BVH quality). The record's geometry
//     points at the pose buffer, never at the bind pose. Deformable draws without a pose path
//     stay skipped (stats().skippedDeformable).
//   * Source classes: RtSourceClass::Foliage (grass / small plants) is traced only when
//     RtSceneSettings::foliage is on (default off: dense instances would bloat the TLAS).
#pragma once
#include "../gfx/Gfx.h"
#include "PrismaGpuRetirement.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiverse::render {

enum class RtDebugView : uint8_t { Off = 0, Instance = 1, Distance = 2, Mask = 3, Primitive = 4 };
const char* rtDebugViewName(RtDebugView view);
// "off", "instance", "distance", "mask", "primitive"; false for anything else.
bool parseRtDebugView(std::string_view text, RtDebugView& out);

// Vertex layouts the hit shader can read (RtHitShading.h / RtReflectionShaders.h).
// Mesh: position, normal, RGBA8 colour at offsets 0 / 12 / 24 of any stride >= 28 (MeshVertex,
// terrain chunk vertices and other custom layouts with that prefix).
enum class RtVertexLayout : uint8_t { Model = 0, Mesh = 1 };

// What a source is, for selection switches. General: always eligible. Foliage: grass, flowers and
// other dense small plants, traced only with RtSceneSettings::foliage (trees are General: trunks
// opaque, leaves alpha-tested).
enum class RtSourceClass : uint8_t { General = 0, Foliage = 1 };

// Why a source is in the scene (diagnostics: renderbench rayTracing.instanceList, rt/phantoms).
enum class RtSourceOrigin : uint8_t { Unknown = 0, DrawModel = 1, Registered = 2, DrawMesh = 3, Terrain = 4 };
const char* rtSourceOriginName(RtSourceOrigin origin);
// Colour of TLAS row `row` in the instance debug views (RtDebugShaders hashColor(custom + 1), the reflection
// kernel's instance debug): 8-bit sRGB-agnostic values in [0, 1] as written to the view.
inline void rtDebugInstanceColor(uint32_t row, float rgb[3]) {
    uint32_t v = row + 1u;
    v = v * 747796405u + 2891336453u;
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    v = (v >> 22u) ^ v;
    rgb[0] = float(v & 255u) / 255.0f * 0.75f + 0.2f;
    rgb[1] = float((v >> 8u) & 255u) / 255.0f * 0.75f + 0.2f;
    rgb[2] = float((v >> 16u) & 255u) / 255.0f * 0.75f + 0.2f;
}

// One drawn primitive / mesh of the frame. world: column-major object->world 4x4.
struct RtSourceItem {
    const void* owner = nullptr;      // identity only (Model* / Mesh*), never dereferenced
    uint64_t ownerRevision = 0;       // Model::geometryRevision (bump = geometry changed)
    uint64_t objectId = 0;            // stable render-object id; 0 = derived by RtScene
    uint64_t primitive = 0;           // identity of the primitive inside owner (e.g. Primitive*)
    int32_t materialIndex = -1;
    gfx::AccelTriangleGeometry geometry;   // geometry.opaque = !alpha-tested
    float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    uint8_t mask = gfx::kAccelMaskOpaque;
    bool doubleSided = false;
    bool paletteBatch = false;
    bool deformable = false;          // deforming geometry WITHOUT a pose buffer: skipped
    // Deforming geometry with a pose buffer (geometry.vertexBuffer): per-object updatable BLAS,
    // refit after the pose updater wrote the pose. poseRevision changes when the pose changed
    // (0 = unknown: treated as changed every frame); poseJob is opaque data for the updater.
    bool deforming = false;
    uint64_t poseRevision = 0;
    uint32_t poseJob = 0xFFFFFFFFu;
    uint8_t sourceClass = 0;          // RtSourceClass
    // Hit material of Mesh-layout sources (custom renderers): roughness / metallic of the lit
    // vertex-colour material (< 0 = default 0.6 / 0). Material identity for the RT tables is
    // `material` when set (one entry per distinct pointer), else the shared mesh material.
    float meshRoughness = -1.0f, meshMetallic = -1.0f;
    // Hit shading (RT reflections): the material object the draw used (Material* of the drawn list,
    // identity for RtSceneTables; may be null for meshes) and the draw tint. vertexLayout tells the
    // hit shader how to read geometry.vertexBuffer (RtVertexLayout).
    const void* material = nullptr;
    float tint[4] = {1, 1, 1, 1};
    uint8_t vertexLayout = 0;         // RtVertexLayout::Model (60 B ModelVertex) / Mesh (28 B MeshVertex)
    // Object-space bounds of the geometry (distance selection). hasBounds=false: always in range.
    bool hasBounds = false;
    float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};
    // Provenance (diagnostics only): node of the owner model (-1 = none) and why the source was added.
    int32_t node = -1;
    RtSourceOrigin origin = RtSourceOrigin::Unknown;
};

// Published per TLAS instance, in TLAS order (ascending userId).
struct RtInstanceRecord {
    uint32_t userId = 0;              // stable RtInstanceTable row == instanceCustomIndex/userID
    uint64_t objectId = 0;
    const void* owner = nullptr;
    uint64_t primitive = 0;
    int32_t materialIndex = -1;
    uint8_t mask = 0, flags = 0;      // AccelInstanceMask / AccelInstanceFlags
    bool paletteBatch = false;
    uint64_t blasKey = 0;
    float transform[12] = {};         // row-major 3x4 object->world
    // Hit shading inputs copied from the source (valid for the frame that built this list).
    const void* material = nullptr;   // Material* of the draw (null: mesh / unknown)
    float tint[4] = {1, 1, 1, 1};
    uint8_t vertexLayout = 0;         // RtVertexLayout
    bool doubleSided = false;
    bool deforming = false;           // geometry.vertexBuffer is the object's pose buffer
    float meshRoughness = -1.0f, meshMetallic = -1.0f;
    gfx::AccelTriangleGeometry geometry;   // buffers + offsets the BLAS was built from
    // Provenance (diagnostics): the source's node / origin and object-space bounds (hasBounds).
    int32_t node = -1;
    RtSourceOrigin origin = RtSourceOrigin::Unknown;
    bool hasBounds = false;
    float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};
};

struct RtSceneSettings {
    // Selection independent of the camera frustum: sources whose world bounds come within
    // rayDistance of the viewer (setViewer) are traced; wholeScene traces every source while the
    // count fits maxInstances (else falls back to the sphere). Over budget: nearest first.
    float rayDistance = 64.0f;
    bool wholeScene = false;
    size_t maxBlasBytes = 0;                      // 0 = only the GpuAllocationBudget limits BLAS memory
    uint32_t maxInstances = 65536;
    uint32_t maxBlasBuildsPerFrame = 64;          // hitch control: the rest waits a frame
    uint64_t maxBlasTrianglesPerFrame = 4000000;
    uint32_t maxCompactionsPerFrame = 32;
    uint32_t evictAfterFrames = 240;              // unused BLAS are retired after this
    bool compaction = true;
    bool refit = true;
    // Deforming geometry (per-object updatable BLAS). Refits per frame are capped; within
    // refitFullRateDistance of the viewer a changed pose is refit every frame, beyond it every
    // ceil(distance / refitFullRateDistance) frames (at most refitMaxInterval). After
    // rebuildAfterRefits refits the BLAS is rebuilt (refit BVHs degrade as the pose drifts).
    uint32_t maxBlasRefitsPerFrame = 32;
    float refitFullRateDistance = 16.0f;
    uint32_t refitMaxInterval = 8;
    uint32_t rebuildAfterRefits = 120;
    // RtSourceClass::Foliage sources (grass) are traced only when on.
    bool foliage = false;
};

struct RtSceneStats {
    uint64_t frames = 0;
    uint32_t sources = 0, instances = 0;
    uint32_t skippedDeformable = 0, skippedInvalid = 0, skippedPending = 0, skippedCapacity = 0;
    uint32_t skippedDistance = 0, skippedDuplicate = 0, skippedBudget = 0;
    uint32_t skippedFoliage = 0, skippedPose = 0;  // foliage off; pose updater refused
    uint32_t deformingInstances = 0;              // instances with a per-object updatable BLAS
    uint32_t blasRefitsThisFrame = 0, refitsDeferred = 0, deformRebuildsThisFrame = 0;
    uint64_t blasRefits = 0, deformRebuilds = 0, poseUpdates = 0, blasRefitFailed = 0;
    uint32_t tableSize = 0;                       // highest userId + 1 (RtInstanceTable rows)
    uint32_t blasCached = 0, blasBuiltThisFrame = 0, compactionsThisFrame = 0;
    uint64_t blasBuilds = 0, blasEvicted = 0, blasFailed = 0, compactions = 0;
    uint64_t tlasBuilds = 0, tlasRefits = 0, tlasUnchanged = 0, tlasFailed = 0, budgetDenied = 0;
    size_t blasBytes = 0, tlasBytes = 0;
    bool topLevelValid = false;
};

// Backend seam: gfx::Device in the engine, a recording fake in the CPU contract tests.
class RtAccelBackend {
public:
    virtual ~RtAccelBackend() = default;
    virtual bool supported() const = 0;
    virtual gfx::AccelerationStructureHandle createBlas(const gfx::BottomLevelAccelDesc&) = 0;
    // In-place update of a BLAS built with kAccelAllowUpdate (same shape). Default: unsupported.
    virtual bool refitBlas(gfx::AccelerationStructureHandle, const gfx::BottomLevelAccelDesc&) { return false; }
    virtual gfx::AccelerationStructureHandle createTlas(const gfx::TopLevelAccelDesc&) = 0;
    virtual bool buildTlas(gfx::AccelerationStructureHandle, const gfx::AccelInstance*, uint32_t, bool refit) = 0;
    virtual bool compact(gfx::AccelerationStructureHandle) = 0;
    virtual void destroy(gfx::AccelerationStructureHandle) = 0;
    virtual bool info(gfx::AccelerationStructureHandle, gfx::AccelStructureInfo&) const = 0;
    virtual uint64_t submissionFence() const = 0;
    virtual uint64_t completedFence() const = 0;
    // Presentation GPU budget (GpuAllocationBudget); false = denied.
    virtual bool reserve(size_t bytes) = 0;
    virtual void retire(size_t bytes, uint64_t fence) = 0;
};
std::unique_ptr<RtAccelBackend> makeDeviceRtBackend(gfx::Device& device);

class RtDebugPass;

class RtScene {
public:
    explicit RtScene(std::unique_ptr<RtAccelBackend> backend, RtSceneSettings settings = {});
    ~RtScene();   // retires everything through the backend (deferred destruction)
    RtScene(const RtScene&) = delete;
    RtScene& operator=(const RtScene&) = delete;

    void setSettings(const RtSceneSettings& s) { settings_ = s; }
    const RtSceneSettings& settings() const { return settings_; }

    // Frame: beginFrame, add every drawn source, build (inside a GPU frame, outside passes).
    void beginFrame();
    void add(const RtSourceItem& item);
    void addExternal(const RtSourceItem& item) { external_.push_back(item); }   // until next build
    // Camera position for the rayDistance selection (no viewer: distance is not applied).
    void setViewer(const float eye[3]) { for (int i = 0; i < 3; ++i) eye_[i] = eye[i]; haveViewer_ = true; }
    bool build();
    // Writes the current pose of a deforming source into source.geometry.vertexBuffer (encoded
    // in the frame, before the BLAS build / refit RtScene encodes right after). False = no pose
    // this frame: a new object is skipped, an existing one keeps its last BLAS.
    // The updater may replace geometry.vertexBuffer / vertexOffset (pose buffer created on demand).
    using PoseUpdater = std::function<bool(RtSourceItem&)>;
    void setPoseUpdater(PoseUpdater updater) { poseUpdater_ = std::move(updater); }
    // Asset unload: drop BLAS of this owner now (retired through the fence).
    void invalidateOwner(const void* owner);
    // Release every structure (shutdown). After a GPU idle wait the backend frees immediately.
    void releaseAll();

    gfx::AccelerationStructureHandle topLevel() const { return stats_.topLevelValid ? tlas_ : gfx::AccelerationStructureHandle{}; }
    const std::vector<RtInstanceRecord>& instances() const { return records_; }
    // Changes whenever the instance list (order, owners, materials, masks) changed.
    uint64_t tableRevision() const { return tableRevision_; }
    const RtSceneStats& stats() const { return stats_; }
    size_t cachedBlas() const { return cache_.size(); }
    // Key of the BLAS cache entry for a source (exposed for tests and diagnostics).
    static uint64_t blasKey(const RtSourceItem& item);
    // Debug view resources (created on first use by the renderer; unused in CPU tests).
    RtDebugPass& debugPass();

private:
    struct BlasEntry {
        gfx::AccelerationStructureHandle handle;
        size_t chargedBytes = 0;
        uint64_t createdFrame = 0, lastUsedFrame = 0;
        uint32_t generation = 0;     // bumps on compaction (storage moved: TLAS must rebuild)
        bool failed = false, compacted = false;
        bool deforming = false;      // per-object updatable BLAS
        uint64_t poseRevision = 0, lastPoseFrame = 0;
        uint32_t refits = 0;
        const void* owner = nullptr;
    };
    static uint64_t deformingKey(const RtSourceItem& item, uint64_t objectId);
    void retireBlas(BlasEntry& e);
    void collect();
    std::unique_ptr<RtAccelBackend> backend_;
    RtSceneSettings settings_;
    std::vector<RtSourceItem> sources_, external_;
    std::unordered_map<uint64_t, BlasEntry> cache_;
    PrismaGpuRetirementQueue<gfx::AccelerationStructureHandle> retired_;
    gfx::AccelerationStructureHandle tlas_;
    uint32_t tlasCapacity_ = 0;
    size_t tlasCharged_ = 0;
    bool tlasBuilt_ = false;
    std::vector<gfx::AccelInstance> instances_, lastInstances_;
    std::vector<uint32_t> lastGenerations_;
    std::vector<RtInstanceRecord> records_;
    std::unordered_map<uint64_t, uint32_t> slots_;   // objectId -> stable userId
    std::vector<uint32_t> freeSlots_;                // released userIds, reused lowest first
    uint32_t nextSlot_ = 0;
    float eye_[3] = {0, 0, 0};
    bool haveViewer_ = false;
    uint64_t tableSignature_ = 0, tableRevision_ = 0;
    uint64_t frame_ = 0;
    RtSceneStats stats_;
    std::unique_ptr<RtDebugPass> debug_;
    PoseUpdater poseUpdater_;
};

// Full-screen debug view of a scene TLAS (inline ray query compute + display blit).
// Vulkan: GLSL GL_EXT_ray_query; Metal: <metal_raytracing> kernel (RtDebugShadersMetal.h).
class RtDebugPass {
public:
    ~RtDebugPass();
    bool init(gfx::Device& dev);      // false (with lastError) when ray query compute is unavailable
    void shutdown();
    // Encodes the ray query dispatch for width x height (inside a frame, outside passes).
    bool dispatch(gfx::AccelerationStructureHandle tlas, RtDebugView view, const float invViewProj[16],
                  const float eye[3], int width, int height, float maxDistance);
    // Draws the last image full screen into the open pass.
    void draw();
    const std::string& lastError() const { return error_; }
    bool ready() const { return compute_.valid() && pipeline_.valid(); }
private:
    gfx::Device* dev_ = nullptr;
    gfx::ComputeHandle compute_;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipeline_;
    gfx::BufferHandle quad_;
    gfx::TextureHandle image_;
    int width_ = 0, height_ = 0;
    bool valid_ = false;
    std::string error_;
};

} // namespace aiverse::render
