// CPU particle system rendered through the RHI. Presentation only: own float math and RNG,
// never read by the simulation, safe to skip, slow down or drop.
//
// Frame:
//   fx.setView(camera, viewProj, fbW, fbH);   // after Renderer3D::beginScene (culling, billboards)
//   fx.update(dt);
//   ... Renderer3D::render(pass) ...          // main pass is left open
//   fx.render(fog);                           // draws into the open pass (depth test, no depth write)
//
// Weak-GPU design (OpenGL ES 3.0 is the floor):
//   * one dynamic vertex buffer uploaded once per frame (GL: orphaned; Metal: per-frame ring),
//     one static 16-bit index buffer, one draw per (texture, blend) batch;
//   * hard particle budget, spawn-rate scale, on-screen size cap and alpha sorting per tier
//     (FxQuality) — fill rate is what kills old Mali/Adreno, so the size cap matters most;
//   * one-shot effects that start off-screen or far away are not spawned at all.
#pragma once
#include "engine/render/RenderDeviceLifetime.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "engine/gfx/Gfx.h"
#include "engine/render/GpuOwnedMemory.h"
#include "FxEffect.h"
#include "FxLiveAppearance.h"
#include "SpectraFxView.h"
#include "SpectraSceneCollision.h"

namespace aiverse::render { class GpuResourceRetirement; class Renderer3D; }
namespace aiverse::fx {

struct QualityLimits {
    int maxParticles;       // pool size: spawns beyond it are dropped
    float spawnScale;       // multiplies burst / rate / perMeter
    float maxScreenSize;    // particle size cap as a fraction of the screen height
    float cullDistance;     // one-shots farther than this from the camera are not spawned
    bool sortAlpha;         // back-to-front sort of alpha-blended particles
};
QualityLimits limitsFor(FxQuality q);

// Default tier: env AIVERSE_PARTICLES=off|low|medium|high, else by GPU name (same weak-GPU list as shadows).
FxQuality defaultQualityFor(const std::string& gpuName, bool mobile);
FxQuality defaultQualityFor(const gfx::Device& dev, bool mobile);

// A texture region for particles. Sprite atlases give a sub-rectangle of a shared texture; particles
// from the same texture share a draw call whatever their region.
struct FxTexture {
    gfx::TextureHandle tex;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
};
// Loads a sprite for a particle texture name (not "builtin:*"). The apps connect
// render::TextureCache::resolve here — the same loader (and future atlas packer) as every sprite.
using TextureLoader = std::function<bool(const std::string& name, FxTexture& out)>;
// A mesh for mesh particles and the "mesh" shape: engine model space (Y up, right-handed, metres).
struct FxMesh {
    std::vector<float3> pos, nrm;     // nrm may be empty (computed)
    std::vector<float2> uv;           // may be empty
    std::vector<uint32_t> idx;        // triangles
};
// Loads a mesh by name (not "builtin:*"): the apps connect render::loadModel here (FBX / OBJ / glTF).
using MeshLoader = std::function<bool(const std::string& name, FxMesh& out)>;
// Reads a content file (`fx/<name>.json`): platform::readContentFile in the apps.
using FileReader = std::function<bool(const std::string& path, std::string& out)>;

struct FxHandle {
    uint32_t id = 0;
    bool valid() const { return id != 0; }
    bool operator==(const FxHandle&) const = default;
};

struct FxFog { float3 color{0.62f, 0.70f, 0.80f}; float density = 0; };  // Renderer3D::lighting fog (linear colour)

// A light carried by particles ("light" module): the apps add these to Renderer3D::lights.
struct FxPointLight { float3 pos; float radius = 1; float3 color{1, 1, 1}; float intensity = 1;
                      uint32_t uid = 0; };   // uid: the carrying particle (stable while it lives)

// A live particle as seen from outside (tests, tools).
struct FxParticleInfo { float3 pos, vel; float size = 0, age = 0, life = 0, rotation = 0; float4 color; int effect = -1, emitter = 0; };

// Stage 29: bounded, presentation-only live particle import from a GPU
// checkpoint. The caller must use a compatible already-defined emitter.
// No authoring source, gameplay ECS state or GPU handles are imported.
struct FxImportedParticle {
    float3 pos{}, vel{};
    float age=0, lifetime=1, size=1;
    float4 tint{1,1,1,1};
    std::array<float,8> programParams{}, customAttributes{};
};

struct FxStats {
    int particles = 0, instances = 0, drawn = 0, batches = 0, drawCalls = 0;
    int trailQuads = 0;     // ribbon segments drawn (included in drawn)
    int meshVerts = 0;      // vertices of mesh particles drawn
    int dropped = 0;        // spawns refused by the budget (since the last resetStats)
    int culled = 0;         // one-shots not started: off-screen or too far
    float fill = 0;         // drawn particle area / screen area: the overdraw particles add
};

class ParticleSystem {
public:
    ParticleSystem();
    ~ParticleSystem();
    ParticleSystem(const ParticleSystem&) = delete;
    ParticleSystem& operator=(const ParticleSystem&) = delete;

    // `dev` may be null: simulation without drawing (tests, headless tools).
    void setGpuDeviceLease(render::RenderDeviceLifetime::Lease lease) {gpuDeviceLease_=std::move(lease);}
    bool init(gfx::Device* dev);
    void shutdown();
    // Optional presentation-only GPU-fenced lifetime manager for editor
    // effect-graph hot reload. Defaults to legacy owner-managed destruction.
    // Manager must outlive this ParticleSystem and its GPU device.
    void setGpuResourceRetirement(render::GpuResourceRetirement* owner) {
        gpuRetirement_ = owner;
    }
    const std::string& lastError() const { return error_; }

    void setQuality(FxQuality q);
    // Low, medium, high. A negative entry restores the engine default.
    void setParticleBudgets(std::array<int,3> budgets);
    static constexpr int maxConfiguredParticles = 65536;
    FxQuality quality() const { return quality_; }
    void setFileReader(FileReader r) { reader_ = std::move(r); }
    void setTextureLoader(TextureLoader l);
    void setMeshLoader(MeshLoader l);
    // Ground height for "collision" (world y = 0 without it): GameView::heightAt in the apps.
    void setGroundHeight(std::function<float(float x, float z)> fn);
    // Owner thread: immutable callbacks in particle simulation coordinates.
    void setSceneCollisionRegistry(std::shared_ptr<const SceneCollisionRegistry> registry,
                                   uint32_t maxQueries=8192);
    SceneCollisionStats sceneCollisionStats() const;
    // Wind (world units / s^2) acting on emitters with "externalForces" (Unity wind zones).
    void setWind(float3 wind);
    // Towards the sun: shading of mesh particles (Renderer3D::lighting.sunDir).
    void setLightDir(float3 dir);
    // Curved worlds (planets), all optional; unset = the flat behaviour, unchanged:
    //  - up(pos): local "up" at a particle position. Gravity / wind (given with +Y up) turn onto it;
    //    ground-aligned / upright particles follow it.
    //  - altitude(pos): height above the ground along up ("collision" ground instead of setGroundHeight).
    //  - view space: particles live in their own stable space (planets: body-local of the camera's body) and
    //    are drawn through `toView` (that space -> the renderer's world); setView() takes the renderer's camera.
    void setUpFunction(std::function<float3(float3 pos)> fn);
    void setAltitudeFunction(std::function<float(float3 pos)> fn);
    void setViewSpace(const render::mat4* toView);

    // Effects by name: "explosion" loads "fx/explosion.json" through the file reader (once).
    // Returns -1 when missing or invalid; the reason is in errors().
    int effect(const std::string& name);
    // Adds or replaces an effect (editor live edit). Particles of a replaced effect are removed.
    int define(const std::string& name, const EffectDef& def);
    // Drops a defined effect: its particles, trails and instances are removed
    // and its definition is freed. The id stays reserved (never reused), so
    // stale ids simply fail; the name becomes free for a later define().
    bool undefine(int id);
    // Drop cached effects so the next effect() reloads them from files (editor: files changed).
    void reloadAll();
    // Render-only overrides for resident plain CPU billboard effects.
    // Identity changes on definition replacement/reset; no particle restart.
    std::optional<LiveFxTarget> liveAppearanceTarget(int id) const;
    std::vector<LiveFxTarget> liveAppearanceTargets(std::size_t limit=24) const;
    bool publishLiveAppearance(int id,std::uint64_t publication,std::uint64_t version,
                               const LiveFxAppearance& value) noexcept;
    const EffectDef* def(int id) const;
    const std::string& effectName(int id) const;
    const std::vector<std::string>& errors() const { return errors_; }
    void clearErrors() { errors_.clear(); }

    // `dir`: emission axis (the effect's "direction" is relative to it, +Y = dir). `scale` sizes
    // the whole effect. Returns an invalid handle when nothing was started (off, culled, budget).
    FxHandle play(int effect, float3 pos, float3 dir = {0, 1, 0}, float scale = 1, float4 tint = {1, 1, 1, 1});
    // Atomic start: VM instance params are set BEFORE prewarm/spawn code.
    // Existing play ABI remains unchanged for legacy games.
    FxHandle playWithProgramParameters(int effect,float3 pos,float3 dir,
                                       float scale,float4 tint,
                                       const std::array<float,8>& params);
    FxHandle play(const std::string& effectName, float3 pos, float3 dir = {0, 1, 0}, float scale = 1, float4 tint = {1, 1, 1, 1});
    // Eight per-instance, read-only particle VM scalar inputs param0..param7.
    // Changes apply to future births; set affectExisting=true to update
    // currently live particles owned by the same generation-safe handle.
    // This does NOT recompile the effect/graph or mutate gameplay ECS.
    bool setProgramParameter(FxHandle h, uint32_t slot, float value,
                             bool affectExisting = false);
    struct ModelInstance {
        FxHandle handle;
        int effect;
        render::mat4 world;
        float time;
        float4 tint;
    };
    void modelInstances(std::vector<ModelInstance>& out) const;
    void move(FxHandle h, float3 pos);                 // attached effects (trails, burning buildings)
    void move(FxHandle h, float3 pos, float3 dir);
    // Consume the final movement on the next update, then stop emission. Idempotent.
    void finish(FxHandle h, float3 position);
    void stop(FxHandle h);                             // stops emitting; live particles fade out
    void kill(FxHandle h);                             // stops and removes its particles at once
    bool playing(FxHandle h) const;                    // still emitting (its particles may outlive it)
    struct InstanceTelemetry { uint64_t serial=0; int effect=-1; uint32_t particles=0; bool emitting=false; float time=0; };
    // Owner-thread snapshot of a single actual CPU instance, no particle traversal.
    InstanceTelemetry instanceTelemetry(FxHandle h) const;
    uint64_t telemetryUpdateSerial() const {return telemetryUpdateSerial_;}
    bool alive(FxHandle h) const;                      // instance exists: emitting or still owns live particles
    void emitManual(FxHandle h);                       // fires the "manual" sub-emitters of its live particles
    void clear();                                      // everything (new match)
    // Explicit presentation-only CPU replay seed; clears live particles and UID history.
    void resetDeterministicSeed(uint32_t seed);

    // Generic camera/view packet: no dependency on a game camera.
    void setView(const SpectraFxView& view);
    // Source-compatible legacy path for cameras with eye/view/proj methods.
    template<class Camera>
    void setView(const Camera& camera,const render::mat4& viewProj,
                 int fbW,int fbH) {
        setView(SpectraFxView::fromCamera(camera,viewProj,fbW,fbH));
    }
    void update(float dt);
    void render(const FxFog& fog,bool deferDisplay=false);
    void renderScene(render::Renderer3D& renderer,const FxFog& fog);
    // Reuses the most recent render() upload. Host supplies a display-referred
    // output pass and original depth, via Renderer3D::addDisplayDraw.
    uint32_t renderDisplay(gfx::Device&,gfx::TextureHandle sceneDepth,int width,int height);
    // Stage 31: optional presentation-only reactive coverage from the
    // ALREADY uploaded current-frame particle geometry. Call after render()
    // inside Renderer3D::addMotionReactiveDraw's open RGBA8 mask pass.
    // No simulation, no GPU pass begin/end, no scene depth writes.
    bool hasReactiveGeometry() const;
    uint32_t renderReactive(gfx::Device& device,
                            gfx::TextureHandle sceneDepth,
                            int width, int height);
    // Lights of emitters with a "light" module (after update): appended to `out`, at most `maxLights`
    // in total (fewer on low tiers). Call between Renderer3D::beginScene and render.
    void collectLights(std::vector<FxPointLight>& out, int maxLights = 32) const;

    // Atomic append: validates all particles/budget/effect before mutation.
    // Only a single-emitter, no-source-dependent GPU subset is supported.
    // Imported particles do not resume emitter spawning. Invalid data leaves
    // all previously live CPU particles unchanged.
    bool importLiveParticles(int effect,const std::vector<FxImportedParticle>& particles);
    void snapshot(std::vector<FxParticleInfo>& out) const;   // every live particle (current size and colour)
    const FxStats& stats() const { return stats_; }
    // SpectraFX owns particle GPU vertex/index buffers and builtin atlas.
    // Loader textures/meshes/ShaderGraph textures are borrowed: exclude.
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const;
    void resetStats() { stats_.dropped = stats_.culled = 0; }

    // Built-in texture names (always available, no files): soft, spark, ring, smoke.
    static const std::vector<std::string>& builtinTextures();
    // Built-in meshes ("builtin:<name>"): cube, sphere, capsule, cylinder, plane, quad (Unity's primitives).
    static const std::vector<std::string>& builtinMeshes();

private:
    struct Impl;
    bool deviceLeaseValid(const gfx::Device& dev) const noexcept {
        return !gpuDeviceLease_.device() || gpuDeviceLease_.validFor(dev);
    }
    render::RenderDeviceLifetime::Lease gpuDeviceLease_;
    std::unique_ptr<Impl> impl_;
    render::GpuResourceRetirement* gpuRetirement_ = nullptr;
    FxQuality quality_ = FxQuality::Medium;
    std::array<int,3> particleBudgets_{-1,-1,-1};
    QualityLimits effectiveLimits(FxQuality q) const;
    FileReader reader_;
    std::vector<std::string> errors_;
    FxStats stats_;
    uint64_t telemetryInstanceSerial_=0,telemetryUpdateSerial_=0;
    uint64_t liveAppearanceSerial_=0;
    uint64_t nextLiveAppearancePublication() noexcept;
    std::string error_;
};

} // namespace aiverse::fx
