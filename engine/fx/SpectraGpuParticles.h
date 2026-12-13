// SpectraFX opt-in Metal GPU billboard emitter with CPU fallback.
// Separate renderer-side resource: never store it in authoritative ECS.
// V1 subset: one additive soft-sprite emitter with configurable burst,
// lifetime, gravity, drag and size. CPU fallback reuses fx::ParticleSystem.
// GPU simulation/vertices never round-trip to CPU during normal frames.
#pragma once
#include "SpectraDepthCollision.h"
#include "SpectraGpuCollisionEvents.h"

#include "ParticleSystem.h"
#include "FxLiveAppearance.h"
#include "FxLiveEmission.h"
#include "SpectraLegacyCurves.h"
#include "SpectraVolumetricParticleGraph.h"
#include "SpectraGpuCheckpoint.h"
#include "SpectraCheckpointExport.h"
#include "SpectraCheckpointFile.h"
#include "SpectraCheckpointReadbackBudget.h"
#include "SpectraGpuAllocationBudget.h"
#include "SpectraSharedSdfGpuCache.h"
#include "SpectraAdaptiveCheckpoint.h"
#include "SpectraActiveParticlePages.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::spectra {
namespace volume {class GpuGasGrid;}

enum class ComputePreference : uint8_t {
    Automatic, CpuOnly, PreferGpu, RequireGpu
};
enum class ComputeBackend : uint8_t { Cpu, Metal, Vulkan };

// Pure RHI selection; never assume that every Metal or Vulkan device supports
// a particular shader. createCompute and the other resource allocations are
// checked at runtime; Automatic/PreferGpu fall back to Cpu on any failure.
ComputeBackend chooseComputeBackend(gfx::Backend backend, bool computeAvailable,
                                    ComputePreference preference);
bool supportsSpectraCompute(const gfx::Device& device,bool ownedAllocation);

// Allocation safety ceiling for the expanded-quad backend, not a global scene limit.
inline constexpr uint32_t kGpuEmitterMaxSlots=262144;
inline constexpr uint32_t kGpuCheckpointCaptureMaxSlots=4096;
inline constexpr uint32_t kGpuPhysicalPageSlots=256;
inline constexpr uint32_t kGpuIdleReclaimSteps=120;
inline constexpr uint32_t gpuInitialPhysicalCapacity(uint32_t limit){return limit<kGpuPhysicalPageSlots?limit:kGpuPhysicalPageSlots;}
inline constexpr uint32_t gpuNextPhysicalCapacity(uint32_t current,uint32_t required,uint32_t limit){
    if(!current||current>limit||required>limit)return 0;
    while(current<required)current=current>limit/2?limit:current*2;
    return current;
}
inline constexpr uint32_t kGpuUInt16QuadMaxSlots=16384;
inline constexpr bool gpuEmitterUsesWideIndices(uint32_t capacity){return capacity>kGpuUInt16QuadMaxSlots;}
// Conservative buffer accounting envelope; not a driver memory measurement.
inline constexpr size_t estimateGpuEmitterAllocation(uint32_t capacity,bool procedural=false){
    return size_t(capacity)*(procedural?384u:512u)+65536u;
}
inline constexpr size_t gpuBillboardGeometryBytes(uint32_t capacity,bool procedural){
    return procedural?size_t(capacity)*40u+12u:
        size_t(capacity)*(160u+6u*(gpuEmitterUsesWideIndices(capacity)?4u:2u));
}
struct ComputeEmitterDesc {
    uint32_t capacity = 1024;          // default only; ceiling is kGpuEmitterMaxSlots
    uint32_t burst = 8;                // particles per call to burstAt
    float lifetime = 0.8f;            // seconds
    float speed = 3.0f;
    float size = 0.35f;               // world metres
    float gravityY = -9.81f;
    float drag = 0.0f;
    std::vector<fx::FxSizeKey> legacySizeOverLife,legacyDragCurve;
    std::vector<fx::FxColorKey> legacyColor;
    bool legacyColorEnabled=false; // empty authored gradient means white, not default fade
    bool legacyCurvesActive()const noexcept{return !legacySizeOverLife.empty()||legacyColorEnabled||!legacyDragCurve.empty();}
    fx::FxQuality quality = fx::FxQuality::High;
    ComputePreference backend = ComputePreference::Automatic;
    // Experimental Metal-only option; no effect on existing CPU/host-gather
    // paths. Requires RHI supportsGpuAuthoredIndirectDraw().
    bool gpuIndirect = false;
    bool gpuOwnedAllocation = false; // opt-in, requires GPU indirect; bounded owned checkpoint v2
    VolumetricParticleMaterial volumeMaterial{};
    bool proceduralBillboards = false; // Metal compact records + indexed instancing
    bool hostGraphSourceTokens = false; // pool opt-in for CPU-owned source metadata and expanded source records
    // Experimental Metal GPU scalar VM (requires strict Stage-22 eligibility).
    // Off by default; unsupported stages/operations execute the full CPU VM.
    bool gpuProgram = false;
    Json particleProgram; // compiled once to fixed ABI, never executed as JSON
    // Optional particle shaderGraph subset sharing the CPU material language.
    // Off by default, validated on the whole EffectDef before Metal routing.
    bool gpuMaterial = false;
    bool gpuBirthRandom = false; // explicit Metal-specific random semantics
    uint32_t gpuBirthSeed = 0;
    Json shaderGraph;
    Json graphInputs; // four vertex graphData source names
    // Opt-in async checkpoint cadence (0 = disabled). One full capture is
    // remains limited to kGpuCheckpointCaptureMaxSlots independently of simulation.
    uint32_t checkpointEveryFrames = 0;
    AdaptiveCheckpointPolicy adaptiveCheckpoint{};
    // Optional shared readback budget; all GPU emitters on one Device should
    // share it. If absent, legacy independent checkpoint behavior is retained.
    std::shared_ptr<CheckpointReadbackBudget> checkpointBudget;
    std::shared_ptr<GpuAllocationBudget> allocationBudget; // same Device only
    float staticSphereRadius=0;
    render::float3 staticSphereCenter{};
    float collisionBounce=0.5f,collisionDampen=0,collisionRadiusScale=0;
    fx::StaticSdfVolume staticSdf;
    bool reportCollisionEvents=false; // opt-in async visual contacts
    bool depthCollision=false; // native GPU-only opt-in, requires RequireGpu
    std::shared_ptr<SharedSdfGpuCache> sharedSdfCache; // optional same-Device immutable payload sharing
};

bool validComputeEmitter(const ComputeEmitterDesc&, std::string* reason = nullptr);

// Read-only checkpoint state. Fresh means the most recent completed capture
// matches the latest submitted GPU frame; it does not guarantee numerical
// CPU/Metal parity or restoration of emitter identity.
struct GpuCheckpointStatus {
    bool gpuActive = false;
    bool pending = false;
    bool complete = false;
    bool fresh = false;
    bool restoreEligible = false;
    bool unsentBirths = false;
    bool stagingRecoveryPending = false; // partial checked GPU inputs; retry next step
    uint64_t currentRevision = 0;
    uint64_t capturedRevision = 0;
    uint64_t frameSerial = 0;
    uint64_t framesBehind = 0; // valid only when complete
    uint32_t physicalSlots = 0;
    uint32_t killsAwaitingGpuFence = 0;
    uint32_t checkpointIntervalFrames = 0;
    uint64_t nextCheckpointRevision = 0;
};

struct ComputeStats {
    uint32_t alive = 0, dropped = 0;
    uint32_t gpuDispatches = 0, drawCalls = 0;
    bool gpuOwnedAllocation = false; // alive is a conservative host estimate, not readback
    uint32_t gpuAllocationRequests=0;
    uint32_t gpuFreeReservationDispatches=0;
    uint32_t gpuAliveIndirectDispatches=0;
    uint32_t hostActiveSlotVisits = 0, hostOccupiedPages = 0; // latest step, no GPU readback
    uint32_t submittedSlots = 0; // dense GPU quads published from live-slot map
    uint32_t gpuFallbacks = 0, lostOnFallback = 0;
    uint32_t recoveredOnFallback=0;
    uint32_t checkpointRequests=0, checkpointCompleted=0, checkpointFailed=0;
    uint32_t checkpointBudgetDenied=0;
    uint32_t checkpointAdaptiveBackoffs=0, checkpointAdaptiveRecoveries=0;
    uint32_t selectivelyKilled=0;
    uint32_t killedSlotsReclaimed=0;
    uint32_t gpuDeviceUnhealthy=0;
    uint32_t gpuKillUploadFailures=0;
    uint32_t gpuStagingUploadFailures=0;
    uint32_t gpuComputeBeginFailures=0;
    uint32_t gpuPassOrderRejections=0;
    uint32_t gpuResetFailures=0;
    uint32_t gpuKillScatterDispatches=0;
    size_t gpuKillIndexBytes=0;
    uint32_t gpuKillFencesPending=0; // host estimate, not GPU observed
    size_t checkpointBytesReturned=0; // valid callback payload bytes, not DMA profiling
    uint32_t gpuCompactDispatches = 0, gpuIndirectDraws = 0;
    uint32_t gpuVmErrorsLastRead = 0;
    bool gpuVmErrorsKnown = false; // unknown until a successful diagnostic read
    // In indirect mode submittedSlots/alive are CPU lifespan estimates;
    // exact GPU alive count stays on GPU and is used as the draw argument.
    size_t gpuBytes = 0, uploadedBytes = 0; // private bytes, excludes shared SDF payload
    uint32_t sharedSdfOffsetWords=0;
    bool sharedSdfPacked=false;
    size_t sharedSdfBytes=0; // referenced bytes, not an additional private allocation
    uint32_t gpuPhysicalGrowths=0,gpuPhysicalGrowthFailures=0;
    uint32_t gpuPhysicalShrinks=0,gpuPhysicalShrinkFailures=0,gpuIdleProofRequests=0;
    uint32_t gpuLiveCompactions=0;
    uint32_t gpuAllocationBudgetDenied=0,gpuBudgetLimitedBirths=0;
    size_t gpuReclaimedBytes=0; // logical released buffer bytes, not driver residency
    size_t gpuGrowthCopiedBytes=0;
};

// A bounded draw-only lookup for GPU-owned compact graph records. Numeric
// lanes avoid NaN/denormal canonicalization of bitcast float attributes.
inline constexpr size_t kGraphLiveAppearanceLimit=16;
inline constexpr size_t graphDrawVertexStride(bool expandedSource) noexcept {return expandedSource?56u:40u;}
inline constexpr size_t graphExpandedSourceBytes(uint32_t capacity,bool expandedSource) noexcept {return expandedSource?size_t(capacity)*64u:0u;}
// CPU-owned scatter indices occupy the first capacity words of slots_.
// Source tokens occupy a non-overlapping tail, two words per physical slot.
inline constexpr size_t hostGraphTokenWordOffset(uint32_t capacity) noexcept {return size_t(capacity);}
inline constexpr size_t hostGraphSlotWordCount(uint32_t capacity) noexcept {return size_t(capacity)*3u;}
inline std::vector<uint32_t> packHostGraphSourceTokens(const std::vector<uint64_t>& tokens){
    std::vector<uint32_t> words;words.reserve(tokens.size()*2u);
    for(auto token:tokens){words.push_back(uint32_t(token));words.push_back(uint32_t(token>>32));}
    return words;
}
inline render::float4 graphLiveSourceKey(uint64_t token) noexcept {
    return {float(token&65535ull),float((token>>16)&65535ull),
            float((token>>32)&65535ull),float((token>>48)&65535ull)};
}
struct GraphLiveAppearanceTable {
    std::array<render::float4,kGraphLiveAppearanceLimit> keys{},tints{};
    size_t count=0;
    bool add(uint64_t token,const fx::LiveFxAppearance& value) noexcept {
        if(!token||!value.valid()||value.size!=1.f||count>=keys.size())return false;
        const auto key=graphLiveSourceKey(token);
        for(size_t i=0;i<count;++i)
            if(keys[i].x==key.x&&keys[i].y==key.y&&keys[i].z==key.z&&keys[i].w==key.w)return false;
        keys[count]=key;
        tints[count]={value.tint[0],value.tint[1],value.tint[2],value.tint[3]};
        ++count;return true;
    }
};

// Caller owns the Device and must release this class before destroying it.
// For Metal, step() must run between beginFrame/endFrame and OUTSIDE passes;
// draw() runs inside the scene's still-open depth-tested pass.
// Legacy ParticleSystem and existing game-module VFX are untouched.
class ComputeParticles final {
public:
    uint32_t allocatedCapacity() const {return physicalCapacity_?physicalCapacity_:desc_.capacity;}
    uint32_t capacityLimit() const {return desc_.capacity;}
    bool sameStaticSdf(const fx::StaticSdfVolume& sdf)const{return desc_.staticSdf.sameSamples(sdf);}
    bool demandGrowthActive() const {return gpuActive()&&gpuDemandGrowth_;}
    // Host-owned allocation has exact slot ownership and bounded seed life;
    // no retirement based only on approximate GPU-owned particle counts.
    bool hostAllocationDrained()const noexcept{
        return gpuActive()&&!gpuAllocationActive_&&!gpuResetDirty_&&!gpuStagingDirty_&&
            freeSlots_.size()==ages_.size()&&pendingStates_.empty()&&pendingKillSlots_.empty()&&killedSlotsAwaitingFrame_.empty();
    }
    // Never use an estimated alive count as proof of GPU-owned emptiness.
    // The never-submitted state is empty by construction; subsequent
    // allocations require an accepted zero-alive proof for this birth epoch.
    bool programAllocationDrained()const noexcept{
        if(!gpuAllocationActive_)return hostAllocationDrained();
        return gpuActive()&&!gpuResetDirty_&&!gpuStagingDirty_&&pendingStates_.empty()&&
               pendingGpuKills_.empty()&&(!gpuAllocationSubmitted_||gpuEmptyProven_);
    }
    bool requestProgramDrainProof();
    bool proceduralBillboardsActive() const {return gpuActive()&&proceduralActive_;}
    ComputeParticles() = default;
    ~ComputeParticles() { shutdown(); }
    ComputeParticles(const ComputeParticles&) = delete;
    ComputeParticles& operator=(const ComputeParticles&) = delete;

    bool init(gfx::Device* device, const ComputeEmitterDesc& description = {});
    void shutdown();
    void clear(); // compatibility API; inspect reason() on GPU failure
    // Checked whole-emitter reset. Metal must have an OPEN graphics frame,
    // outside encoders. Never alters CPU slot bookkeeping on upload failure.
    bool tryClear();
    // Reproducible GPU particle-slot allocation, not cross-backend RNG parity.
    bool resetGpuAllocationSeed(uint32_t seed);
    bool resetGpuShaderSeed(uint32_t seed);
    bool burstAt(fx::float3 position, fx::float3 direction = {0,1,0},
                 fx::float4 tint = {1,1,1,1},uint64_t sourceToken=0,
                 const fx::LiveGraphEmission* birthOverride=nullptr);
    fx::LiveGraphEmission authoredBirth(float rate)const noexcept{return {rate,desc_.lifetime,desc_.speed};}
    // Renderer-only source token. 0 means unowned one-shot particles.
    // Cancel pending births and queue an ordered GPU kill for submitted slots.
    // Slots cannot be reused until the next successful GPU step submission.
    bool killSourceParticles(uint64_t sourceToken);
    // Set the frame view before step(); changing a previously culled view
    // invalidates the compact geometry until the next step (dt=0 is valid).
    // One fresh previous-frame publication per step; no CPU fallback.
    bool setDepthCollisionSnapshot(const DepthCollisionSnapshot& snapshot);
    void clearDepthCollisionSnapshot(){depthSnapshot_={};}
    void setView(const fx::SpectraFxView& view);
    template<class Camera>
    void setView(const Camera& camera,const render::mat4& projection,int width,int height) {
        return setView(fx::SpectraFxView::fromCamera(camera,projection,width,height));
    }
    // Opt-in nearest-cell gas drag on existing GPU particles. Same Device,
    // active frame, after gas step and before particle integration. No CPU fallback.
    bool stepWithVolume(float dt,volume::GpuGasGrid& gas,float dragPerSecond);
    // Call after a successful particle step; rates are per live particle per second.
    bool depositIntoVolume(volume::GpuGasGrid& gas,render::float3 rates,float dt);
    bool step(float dt);                    // once per presentation frame
    // Direction points from the particle towards the light. Linear RGB.
    bool setVolumeLight(render::float3 direction,render::float3 color);
    // Host must supply a separate, sampled current-frame opaque depth texture,
    // NOT the depth attachment of the open color pass. Full viewport only.
    // Prepare after step or camera change, before opening a graphics pass.
    bool prepareVolumeSort();
    // Render-only optical multipliers; preserve the authored particle bounds
    // and GPU record stream (including culling and sorted record order).
    static bool validLiveVolumeAppearance(const fx::LiveFxAppearance& value) noexcept {
        return value.valid()&&value.size==1.f;
    }
    bool liveVolumeAppearanceEligible() const noexcept {
        return gpuActive()&&desc_.volumeMaterial.enabled&&viewReady_&&verticesReady_&&
               !gpuResetDirty_&&!gpuStagingDirty_&&pipeline_.valid()&&
               desc_.quality!=fx::FxQuality::Off&&drawCount_>0&&
               (!desc_.volumeMaterial.sortBackToFront||volumeSortReady_);
    }
    bool drawWithVolumeDepth(gfx::TextureHandle opaqueDepth,const fx::FxFog& fog={},
                             const fx::LiveFxAppearance& appearance={});
    // Dedicated coupled graph only: never apply a global tint to a pool.
    bool liveDedicatedBillboardAppearanceEligible() const noexcept {
        return gpuActive()&&proceduralActive_&&!desc_.hostGraphSourceTokens&&
               !desc_.volumeMaterial.enabled&&viewReady_&&verticesReady_&&
               !gpuResetDirty_&&!gpuStagingDirty_&&pipeline_.valid()&&
               desc_.quality!=fx::FxQuality::Off&&drawCount_>0;
    }
    bool liveCoupledAppearanceEligible(bool depthAware) const noexcept {
        if(desc_.volumeMaterial.enabled)
            return depthAware==desc_.volumeMaterial.depthAware&&liveVolumeAppearanceEligible();
        return !depthAware&&liveDedicatedBillboardAppearanceEligible();
    }
    bool liveGraphAppearancePublished() const noexcept {
        return gpuActive()&&(gpuAllocationActive_||hostGraphTokens_)&&(proceduralActive_||expandedGraphTokens_)&&!desc_.volumeMaterial.enabled&&
               viewReady_&&verticesReady_&&!gpuResetDirty_&&!gpuStagingDirty_&&pipeline_.valid()&&
               desc_.quality!=fx::FxQuality::Off;
    }
    bool liveGraphAppearanceEligible() const noexcept {
        return liveGraphAppearancePublished()&&drawCount_>0;
    }
    // A published empty draw stream needs no draw call. Never infer this
    // from an estimated GPU particle count or a failed/omitted step.
    bool liveGraphAppearanceEmpty()const noexcept{
        return liveGraphAppearancePublished()&&drawCount_==0;
    }
    void draw(const fx::FxFog& fog = {},const fx::LiveFxAppearance& appearance={},
              const GraphLiveAppearanceTable& sources={}); // inside render pass
    ComputeBackend backend() const { return backend_; }
    bool ready() const { return initialized_; }
    bool gpuActive() const { return initialized_ && backend_ != ComputeBackend::Cpu; }
    bool gpuIndirectActive() const { return gpuActive() && gpuIndirectActive_; }
    bool gpuProgramActive() const {
        return gpuActive() && desc_.gpuProgram && !desc_.particleProgram.isNull();
    }
    bool setProgramParameter(uint32_t slot,float value,bool affectExisting=false);
    // Between completed frames only. Returns false when unavailable; failure
    // must never be interpreted as zero VM errors.
    bool readGpuVmErrors(uint32_t& count);
    // Optional 32-byte async counter snapshot (includes exact draw and LOD counts). Results describe the captured
    // submission, not the current frame. No mandatory per-frame readback.
    struct AllocationCounters {
        uint32_t alive=0,free=0,reservedBase=0,admitted=0;
        uint64_t revision=0;
        uint32_t visible=0; // actual draw population after frustum and LOD
        uint32_t lodRejected=0; // in-frustum population omitted by Medium quality
    };
    bool requestAllocationCounters(std::function<void(bool,AllocationCounters)> callback);
    // Blocking QA diagnostic, between completed frames only. No normal-frame
    // readback. Checks exact partition of physical slots and draw arguments.
    struct AllocationAudit {
        AllocationCounters counters{};
        uint32_t capacity=0,vmErrors=0;
        gfx::DrawIndexedIndirectCommand draw{};
        std::vector<uint64_t> liveOwners;
    };
    bool auditGpuAllocation(AllocationAudit& out);
    // Asynchronous 4-byte diagnostics. Accepted requests invoke callback
    // after a later frame; shutdown invalidates callbacks safely.
    bool requestGpuVmErrors(std::function<void(bool,uint32_t)> callback);
    // Request exactly once after a successful step, before another step.
    // Callback may be canceled by reset/restore/shutdown; never blocks.
    bool requestGpuCollisionEvents(GpuCollisionCallback callback);
    // Blocking diagnostics only, between COMPLETED frames (Metal's readBuffer
    // rejects open command buffers). This is not CPU ParticleSystem import.
    bool captureGpuCheckpoint(GpuCheckpoint& out);
    bool restoreFreshGpuCheckpoint();
    bool exportRestoreCheckpoint(const std::string& identity,std::vector<uint8_t>& bytes) const;
    bool importRestoreCheckpoint(const std::string& expectedIdentity,const std::vector<uint8_t>& bytes);
    bool retainFreshGpuCheckpoint();
    bool restoreHistoricalGpuCheckpoint(uint64_t id);
    std::vector<uint64_t> historicalGpuCheckpointIds() const;
    // Enqueues bounded async chunks, returns false if it cannot start.
    // Callback reports whether all three buffers formed a complete snapshot.
    bool requestGpuCheckpoint(std::function<void(bool)> callback = {});
    const std::string& reason() const { return reason_; }
    const ComputeStats& stats() const { return stats_; }
    // No GPU readback; status is a snapshot of local bookkeeping only.
    GpuCheckpointStatus checkpointStatus() const;
    // Copies only the latest fully completed checkpoint at the CURRENT GPU
    // revision. No GPU access, no blocking readback, and <=528 KiB + header.
    // Never call this an authoritative ECS save or a replayable history.
    bool exportFreshCheckpoint(std::vector<uint8_t>& bytes,
        size_t maxBytes=kGpuCheckpointExportMaxBytes,
        std::string* reason=nullptr) const;
    const fx::ParticleSystem& cpuFallback() const { return cpu_; }
private:
    struct ParticleState {
        render::float4 positionAge, velocityLife, tint, size;
    };
    struct ProgramParams {
        render::float4 p0{}, p1{};
    };
    // Extra GPU VM storage, not part of the 64-byte ParticleState ABI.
    struct ProgramAttributes {
        render::float4 a0{}, a1{};
    };
    struct Vertex {
        float x,y,z,u,v;
        uint32_t rgba;
        float graph[4];
    };
    struct ExpandedSourceVertex {Vertex base;float owner[4];};
    static_assert(sizeof(ExpandedSourceVertex)==56);
    struct Uniforms {
        render::float4 gravityDt, rightSize, up;
        std::array<uint32_t,4> meta;
        float cullViewProj[16]{};
        render::float4 cullControl{}; // x: valid culling view; yz: viewport pixels; w: LOD far distance
        render::float4 lodEye{}; // xyz: camera position; w: LOD near distance
        render::float4 collisionSphere{}; // centre xyz, obstacle radius (0 disables)
        render::float4 collisionResponse{}; // bounce, dampen, radius scale, SDF offset+1 (0 disables)
        float depthViewProj[16]{},depthInverse[16]{};
        render::float4 depthControl{},depthEye{};
    };
    struct DrawUniforms {
        float viewProj[16];
        float fog[4], camera[4], params[4];
        float right[4],up[4];
    };
    static_assert(sizeof(ParticleState)==64);
    static_assert(sizeof(ProgramParams)==32);
    static_assert(sizeof(ProgramAttributes)==32);
    static_assert(sizeof(Vertex)==40);
    static_assert(sizeof(Uniforms)==352);
    static_assert(sizeof(DrawUniforms)==144);
    struct GraphDrawUniforms {DrawUniforms base;std::array<render::float4,kGraphLiveAppearanceLimit> keys,tints;};
    static_assert(sizeof(GraphDrawUniforms)==656);
    struct VolumeDrawUniforms {DrawUniforms base;render::float4 lightDir,lightColor,lightControl;render::mat4 invVP;render::float4 depthControl,lodControl,sparseControl,liveTint;};
    static_assert(sizeof(VolumeDrawUniforms)==320);

    bool stepImpl(float dt);
    bool stepGpuAllocated(float dt);
    bool growGpuAllocation(uint32_t required);
    bool replaceGpuAllocation(uint32_t next,bool empty,bool compact=false);
    void markGpuAllocationUsed();
    void retireAllocationCharge(size_t bytes,uint64_t fence);
    bool shrinkEmptyGpuAllocation();
    void serviceGpuIdleReclaim(uint32_t pendingBirths);
    void bindGpuAllocationBuffers();
    bool initGpu();
    bool initCpu();
    void releaseGpu();
    void switchToCpu(const std::string& why);
    gfx::Device* device_ = nullptr;
    ComputeEmitterDesc desc_;
    DepthCollisionSnapshot depthSnapshot_{};
    uint64_t collisionEpoch_=0,collisionFrame_=0;
    bool collisionReadable_=false,collisionReadPending_=false;
    void invalidateCollisionEvents(){++collisionEpoch_;collisionReadable_=false;}
    void fillDepthUniforms(Uniforms& u);
    // Separate shader birth stream; zero disables authored seeded randomness.
    uint32_t shaderBirthSeed_=0, shaderBirthOrdinal_=0;
    bool shaderBirthSeedEnabled_=false;
    ComputeBackend backend_ = ComputeBackend::Cpu;
    fx::ParticleSystem cpu_;
    int cpuEffect_ = -1;
    gfx::ComputeHandle compute_,compactAllocationCompute_,volumeDragCompute_;
    gfx::ShaderHandle vertexShader_;
    gfx::PipelineHandle pipeline_;
    gfx::BufferHandle states_, seeds_, slots_, vertices_, indices_, liveSlots_;
    gfx::BufferHandle gpuAliveCurrent_,gpuAliveNext_,gpuDispatchArgs_;
    gfx::BufferHandle gpuSourceOwners_; // uint2 per physical slot, GPU-owned mode only
    gfx::BufferHandle killSlots_; // 4 bytes per dead physical slot, scatter mode 6
    gfx::BufferHandle aliveCounter_, gpuDrawArgs_;
    gfx::BufferHandle seedProgramParams_, stateProgramParams_, gpuVmPayload_;
    gfx::BufferHandle graphSources_; // 4 material lanes + optional immutable SDF, slot 13
    std::shared_ptr<SharedSdfGpuPayload> sharedSdfPayload_;
    gfx::BufferHandle vmErrors_;
    gfx::BufferHandle stateAttributes_; // compute slot 11, 8 scalar VM registers/particle
    gfx::TextureHandle texture_,volumeTexture_,drawVolumeDepth_,volumeBrickMap_;
    render::float4 volumeSparseControl_{};
    gfx::ComputeHandle volumeSortCompute_{};
    gfx::BufferHandle volumeSortKeys_{},volumeSortedRecords_{};
    uint32_t volumeSortCapacity_=0;
    size_t volumeSortCharge_=0;
    uint64_t volumeSortFence_=0;
    bool volumeSortReady_=false;
    render::float3 volumeLightDirection_{0,1,0},volumeLightColor_{1,1,1};
    size_t volumeTextureCharge_=0;
    uint64_t volumeTextureFence_=0;
    std::vector<float> ages_;
    ActiveParticlePages activePages_;
    uint32_t drawCount_ = 0; // dense vertices emitted this frame (<= alive)
    std::vector<uint32_t> freeSlots_, pendingSlots_, aliveSlots_;
    std::vector<uint32_t> pendingKillSlots_;
    std::vector<uint64_t> pendingGpuOwners_,pendingGpuKills_;
    struct BirthEstimate {double expires;uint32_t count;};
    std::deque<BirthEstimate> gpuBirthEstimates_;
    double gpuAllocationClock_=0;
    uint64_t gpuEstimatedBirths_=0;
    bool gpuAllocationActive_=false, gpuAllocationSubmitted_=false;
    uint32_t physicalCapacity_=0;
    bool gpuDemandGrowth_=false;
    size_t gpuAllocationCharge_=0;
    uint64_t gpuAllocationLastFence_=0;
    bool gpuGrowthBudgetBlocked_=false;
    uint32_t gpuIdleSteps_=0;
    uint64_t gpuBirthEpoch_=0; // invalidates asynchronous empty proofs
    bool gpuEmptyProven_=false;
    uint32_t gpuCompactTarget_=0;
    bool gpuCullViewUsed_=false; // camera-dependent compact stream
    int viewWidth_=1,viewHeight_=1;
    struct KilledSlotAwaitingFrame {
        uint32_t slot=0;
        uint64_t submittedFrame=0;
    };
    std::vector<KilledSlotAwaitingFrame> killedSlotsAwaitingFrame_;
    std::vector<uint64_t> slotSourceTokens_;
    std::vector<ParticleState> pendingStates_;
    std::vector<ProgramParams> pendingProgramParams_, programStateCache_;
    std::array<float,8> programParams_{};
    std::vector<fx::FxHandle> cpuHandles_;
    size_t cpuHandlePruneAt_ = 64; // amortized pruning of finished handles
    bool programParamsDirty_ = false;
    render::mat4 viewProj_;
    fx::float3 eye_{}, right_{1,0,0}, up_{0,1,0};
    bool initialized_ = false, viewReady_ = false, verticesReady_ = false;
    bool gpuIndirectActive_ = false;
    bool proceduralActive_ = false;
    bool hostGraphTokens_=false,hostGraphTokensDirty_=false;
    bool expandedGraphTokens_=false;
    bool gpuResetDirty_ = false; // failed partial GPU clear; block new births/steps
    bool gpuStagingDirty_ = false; // checked input upload failed; next step retries all input buffers
    ComputeStats stats_;
    std::string reason_;
    std::shared_ptr<uint64_t> readbackLifetime_ = std::make_shared<uint64_t>(0);
    bool asyncErrorPending_ = false;
    bool asyncAllocationCountersPending_=false;
    uint64_t vmFrameRevision_ = 0;
    uint64_t checkpointRevision_ = 0;
    GpuCheckpoint lastCheckpoint_;
    struct HistoricalCheckpoint {uint64_t id;GpuCheckpoint snapshot;};
    std::deque<HistoricalCheckpoint> checkpointHistory_;
    uint64_t nextHistoricalCheckpointId_=1;
    bool restoreGpuSnapshot(const GpuCheckpoint& snapshot);
    bool restoreOwnedGpuSnapshot(const GpuCheckpoint& snapshot);
    bool asyncCheckpointPending_ = false;
    AdaptiveCheckpointCadence checkpointCadence_{};
};

} // namespace aiverse::spectra
