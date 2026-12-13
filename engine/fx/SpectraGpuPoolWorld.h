// AIVERSE SpectraFX Stage 28 — shared visual FX emitter resource groups.
// One persistent ComputeParticles per UNIQUE compatible graph+GPU policy,
// not per game object. All fallback effects share one existing CPU BatchWorld.
// Game-independent, presentation-only; no gameplay ECS handles or authority.
// This is NOT one monolithic GPU particle allocation across all materials.
#pragma once
#include "SpectraGraphRuntime.h"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <limits>
#include <string>
#include <vector>

namespace aiverse::spectra {

// A handle is valid only for the creating GpuPoolWorld and its current
// initialization epoch. Recycled slots always get a new generation.
struct PoolSourceId {
    uint64_t worldEpoch=0;
    uint32_t slot=std::numeric_limits<uint32_t>::max();
    uint32_t generation=0;
    bool valid() const {
        return worldEpoch!=0 && generation!=0 &&
               slot!=std::numeric_limits<uint32_t>::max();
    }
};

// Continuous emission is strictly presentation-only, bounded per-source and
// by the shared PoolWorldBudgets::maxBurstsPerFrame. A lifetime of 0 is infinite.
struct PoolContinuousEmission {
    float burstsPerSecond=0;       // [0,120], rate-based births
    float metresPerBurst=0;        // 0 disables distance-based births
    float lifetimeSeconds=0;      // 0 = until explicitly stopped
    uint32_t maxBurstsPerFrame=8; // [1,64]
};

// Opt-in presentation-only load shedding. Estimates come from the prior
// completed pool step, not a GPU counter or authoritative gameplay state.
// 0 for any max/limit means no limit of that type.
struct PoolLoadSheddingPolicy {
    bool enabled=false;
    uint32_t maxContinuousBurstsPerFrame=64;
    uint32_t reserveManualBursts=16;
    uint32_t estimatedParticleSoftLimit=0;
    size_t maxReadbackBytesInFlight=0;
    uint32_t recoverBelowPercent=85; // [1,100] hysteresis; < threshold * percent/100
};

struct PoolWorldBudgets {
    uint32_t maxGpuGroups = 16;        // unique compiled graph + backend policy
    uint32_t maxGroupCapacity = 1024;  // configurable allocation per group
    uint32_t maxBurstsPerFrame = 256;  // global presentation submission limit
    uint32_t maxSources = 4096;        // live per-source emitter handles
    PoolLoadSheddingPolicy loadShedding{};
    fx::FxQuality quality = fx::FxQuality::High;
    // Budget is shared across all GPU groups owned by this world. Optionally
    // supply the SAME external budget to other worlds/GraphRuntime instances
    // using this Device. The defaults reserve RHI room for other readbacks.
    CheckpointReadbackLimits checkpointReadback{};
    std::shared_ptr<CheckpointReadbackBudget> sharedCheckpointBudget;
    // Aggregate conservative physical allocation envelopes, including overlap.
    // Zero inherits the Device limit; conflicting nonzero limits are rejected.
    size_t maxGpuAllocationBytes=0;
    std::shared_ptr<GpuAllocationBudget> sharedAllocationBudget;
};

struct PoolCheckpointStats {
    uint32_t activeGroups=0, pendingGroups=0, freshGroups=0;
    uint32_t staleGroups=0, missingGroups=0, restoreEligibleGroups=0;
    uint32_t exportReadyGroups=0; // complete, same revision, no pending reads or kills
    uint32_t stagingRecoveryGroups=0; // checked input upload retry required
    uint64_t requests=0, completed=0, failed=0, budgetDenied=0;
    uint64_t adaptiveBackoffs=0, adaptiveRecoveries=0;
    uint32_t maximumCurrentIntervalFrames=0;
    uint32_t killedSlotsAwaitingFence=0;
    uint64_t killedSlotsReclaimed=0;
    // The supported Metal compute Device reports health; other RHIs are
    // "unknown", NOT healthy by assertion.
    bool gpuDeviceHealthKnown=false;
    bool gpuDeviceHealthy=false;
    uint64_t gpuDeviceUnhealthy=0;
    uint64_t gpuKillUploadFailures=0;
    uint64_t gpuStagingUploadFailures=0;
    uint64_t gpuComputeBeginFailures=0;
    uint64_t gpuResetFailures=0;
    uint64_t gpuPassOrderRejections=0;
    uint64_t killScatterDispatches=0;
    size_t killIndexBytes=0;
    size_t bytesReturned=0; // successful callback payload, not GPU DMA metrics
    // If explicitly shared with other worlds, these budget counters reflect
    // the full shared scheduler, not only this GpuPoolWorld.
    CheckpointReadbackStats budget{};
};

// Reset is an ordered, restartable GPU-group transaction, not a single
// cross-device atomic command buffer. Records exactly which groups accepted
// reset uploads. Scene emission must stay blocked while retryRequired is true.
// A privacy-safe read-only view of one pooled GPU group. Does not expose
// effect names, serialized graph keys, shader code or scalar VM values.
struct PoolGpuGroupSummary {
    size_t index=0;
    uint32_t estimatedAlive=0;
    size_t allocatedGpuBytes=0;
    bool gpuActive=false;
    bool stepAccepted=false;
    bool resetAccepted=false;
    bool exportReady=false;
    GpuCheckpointStatus checkpoint{};
};

struct PoolResetReport {
    bool retryRequired=false;
    bool deviceLost=false;       // requires explicit host graphics-device recovery
    uint32_t groupCount=0;
    uint32_t groupsAccepted=0;
    uint32_t failedGroup=std::numeric_limits<uint32_t>::max();
    uint64_t attempts=0;
};

// CPU-side reconstruction recipe. No old graphics handles, entity IDs,
 // GPU particles or simulation time. Suitable for an explicit NEW pool after
 // a graphics Device loss, not a transparent restoration of live FX.
struct PoolRecoveryEffect {
    std::string name;
    fx::EffectDef effect;
    GraphRuntimeOptions options{};
    InstanceParameterTable named;
    std::array<float,8> defaults{};
    DataInterfaceBindings dataBindings{};
    Json authoredGraph,graphOverrides; // optional bounded authoring provenance
};
struct PoolRecoveryManifest {
    PoolWorldBudgets budgets{};
    std::vector<PoolRecoveryEffect> effects;
};

// Pooled-only approximation: one unconditional collision child, no inherited
// attributes. Dedicated GraphRuntime still rejects authored sub-emitters.
inline GraphGpuEligibility inspectPoolGraphGpuEligibility(const fx::EffectDef& effect,
        GraphRuntimeOptions options,std::string* child=nullptr) {
    if(child)child->clear();
    if(!options.routePoolCollisionChildren||effect.emitters.size()!=1||effect.emitters[0].subEmitters.empty())
        return inspectGraphGpuEligibility(effect,options);
    const auto& e=effect.emitters[0];
    if(e.collision.enabled&&e.subEmitters.size()==1){
        const auto& sub=e.subEmitters.front();
        if(sub.on==fx::FxSubEvent::Collision&&sub.chance==1.f&&
           !sub.inheritColor&&!sub.inheritSize&&!sub.inheritRotation&&!sub.inheritLifetime&&!sub.inheritDuration&&
           fx::vfxgraph_detail::nameOk(sub.effect)){
            auto gpu=effect;gpu.emitters[0].subEmitters.clear();
            options.reportCollisionEvents=true;
            auto result=inspectGraphGpuEligibility(gpu,options);
            if(result.eligible&&child)*child=sub.effect;
            return result;
        }
    }
    return inspectGraphGpuEligibility(effect,options);
}

struct PoolWorldStats {
    uint32_t gpuGroups = 0, cpuDefinitions = 0;
    uint32_t activeSources=0;
    uint64_t continuousBursts=0, continuousSkipped=0;
    uint64_t pressureSkipped=0; // additional dropped automatic births
    uint32_t continuousFrameBudget=0;
    bool pressureActive=false;
    bool particlePressureLatched=false, readbackPressureLatched=false;
    uint64_t pressureHeldFrames=0;
    uint32_t sourceCapacity=0;
    uint64_t selectiveKillRequests=0;
    uint64_t collisionChildRequests=0,collisionChildrenPlayed=0,collisionChildrenDropped=0;
    uint32_t submittedBursts = 0, rejectedBursts = 0, frameBursts = 0;
    uint32_t cpuDrawCalls = 0, gpuDrawCalls = 0;
    uint32_t cpuParticles = 0, gpuParticlesEstimated = 0;
    size_t gpuBytes = 0; // private live groups plus unique shared SDF bytes
    size_t sharedSdfBytes=0,sharedSdfEntries=0;
    size_t sharedSdfPayloadBytes=0,sdfAtlasBytes=0,sdfAtlasPages=0;
};

inline constexpr size_t kLivePrivateProgramLimit=4;
inline constexpr bool canAddLiveProgramGeneration(size_t prior,bool current)noexcept{
    return prior<kLivePrivateProgramLimit&&prior+size_t(current)<kLivePrivateProgramLimit;
}
// The original shared group plus bounded private generations form one
// logical appearance owner. Group slots are unique within this set.
struct LiveProgramGroupSet {
    std::array<size_t,kLivePrivateProgramLimit+1> slots{};
    size_t count=0;
    bool add(size_t index)noexcept{
        if(count>=slots.size()||contains(index))return false;
        slots[count++]=index;return true;
    }
    bool contains(size_t index)const noexcept{
        for(size_t i=0;i<count;++i)if(slots[i]==index)return true;
        return false;
    }
    template<class Accepted> bool all(Accepted accepted)const{
        if(!count)return false;
        for(size_t i=0;i<count;++i)if(!accepted(slots[i]))return false;
        return true;
    }
};
struct LivePoolProgramTarget {
    uint64_t publication=0,version=0;
    Json program;
    std::string name;
};
struct LivePoolGraphTarget {
    uint64_t publication=0,version=0;
    Json graph,overrides,program;
    bool graphIsBase=false; // program-only migration changed compiled program
    std::string name;
};
class GpuPoolWorld final {
public:
    GpuPoolWorld() = default;
    ~GpuPoolWorld() { shutdown(); }
    GpuPoolWorld(const GpuPoolWorld&) = delete;
    GpuPoolWorld& operator=(const GpuPoolWorld&) = delete;

    // Init/destroy outside active graphics encoders; Device outlives this world.
    bool init(gfx::Device* device, PoolWorldBudgets budgets = {});
    void shutdown();

    // Definitions are cached by FULL serialized effect + GPU options. Two
    // different source names may share one GPU group when truly identical.
    // Unsupported effects are preserved in a shared CPU BatchWorld; RequireGpu
    // rejects rather than approximating. Definitions survive visual reset.
    bool defineGraph(const std::string& name,const Json& graph,
                     const Json& overrides = Json::object(),
                     const GraphRuntimeOptions& options = {});
    bool defineEffect(const std::string& name,const fx::EffectDef& effect,
                      const GraphRuntimeOptions& options = {});
    // The registry and immutable provider snapshots are owned by the host.
    // Bind between frames, after init/recovery. Successful rollback detaches it.
    bool setDataInterfaceRegistry(const DataInterfaceRegistry* registry) {
        if(!initialized_ || frameOpen_)return false;
        dataRegistry_=registry;dataStats_={};return true;
    }
    const DataInterfaceSampleStats& dataInterfaceStats() const {return dataStats_;}
    bool setNamedParameter(const std::string& effectName,
                           const std::string& parameterName,float value);
    // Can be changed between frames. Never throttles manually submitted
    // bursts, just the continuous sources ticked before a pool GPU step.
    bool setLoadShedding(PoolLoadSheddingPolicy policy);
    const PoolLoadSheddingPolicy& loadShedding() const {
        return budgets_.loadShedding;
    }

    // One-shot births only. Different logical sources may provide independent
    // eight-scalar VM parameter snapshots without changing living particles
    // owned by other sources in the same GPU group.
    bool burst(const std::string& effectName, fx::float3 position,
               fx::float3 direction = {0,1,0},
               fx::float4 tint = {1,1,1,1},
               const std::array<float,8>* sourceParams = nullptr);

    // Generation-safe presentation-only source ownership. Each source holds
    // its own parameter snapshot and named effect binding revision.
    // pause/retire prevent FUTURE births. stopSource(source, true) can
    // additionally invalidate that source's living GPU physical slots,
    // preserving unrelated source particles in the same GPU group.
    PoolSourceId createSource(const std::string& effectName);
    bool setSourceNamedParameter(PoolSourceId source,const std::string& name,float value);
    bool pauseSource(PoolSourceId source);
    bool resumeSource(PoolSourceId source);
    bool retireSource(PoolSourceId source);
    bool stopSource(PoolSourceId source,bool killLiving);
    // Read-only preflight for atomic ECS source staging. RHI health may still
    // change after checking; runtime operations always verify again.
    bool canStopSource(PoolSourceId source,bool killLiving) const;
    bool killSourceParticles(PoolSourceId source);
    bool setSourceTransform(PoolSourceId source,fx::float3 position,
                            fx::float3 direction={0,1,0},
                            fx::float4 tint={1,1,1,1});
    bool detachSourceTransform(PoolSourceId source);
    bool configureContinuous(PoolSourceId source,PoolContinuousEmission emission);
    // Checks binding revision without being affected by pause state.
    bool sourceBindingCurrent(PoolSourceId source) const;
    bool sourceActive(PoolSourceId source) const;
    bool emitSource(PoolSourceId source,fx::float3 position,
                    fx::float3 direction={0,1,0},
                    fx::float4 tint={1,1,1,1});

    // Host calls beginPresentationFrame AFTER Device::beginFrame and BEFORE
    // its scene render pass. step() once before the scene pass, draw() once
    // within that pass, endPresentationFrame() afterward.
    bool beginPresentationFrame(const fx::SpectraFxView& view);
    template<class Camera>
    bool beginPresentationFrame(const Camera& camera,const render::mat4& projection,int width,int height) {
        return beginPresentationFrame(fx::SpectraFxView::fromCamera(camera,projection,width,height));
    }
    bool step(float dt);
    void draw(const fx::FxFog& fog = {},render::Renderer3D* renderer=nullptr);
    void endPresentationFrame();
    std::vector<fx::LiveFxTarget> liveAppearanceTargets(size_t limit=24) const;
    std::optional<fx::LiveFxTarget> liveAppearanceTarget(uint64_t publication) const;
    bool publishLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value);
    std::vector<fx::LiveGraphEmissionTarget> liveEmissionTargets(size_t limit=24)const;
    std::optional<fx::LiveGraphEmissionTarget> liveEmissionTarget(uint64_t publication)const;
    bool publishLiveEmission(uint64_t publication,uint64_t version,const fx::LiveGraphEmission& value);
    std::vector<LivePoolProgramTarget> liveProgramTargets(size_t limit=8)const;
    std::optional<LivePoolProgramTarget> liveProgramTarget(uint64_t publication)const;
    bool publishLiveProgram(uint64_t publication,uint64_t version,const Json& program);
    bool rollbackLiveProgram(uint64_t publication,uint64_t version);
    std::vector<LivePoolGraphTarget> liveGraphTargets(size_t limit=2)const;
    std::optional<LivePoolGraphTarget> liveGraphTarget(uint64_t publication)const;
    bool publishLiveGraph(uint64_t publication,uint64_t version,const Json& graph,const Json& overrides);
    // Replay the already-published view/record stream, without opening a
    // normal frame, ticking sources, flushing children or stepping compute.
    bool drawPrepared(const fx::FxFog& fog={},render::Renderer3D* renderer=nullptr);
    bool liveAppearanceFrameReady() const noexcept;

    // Scene-level visual rollback reset; clears ALL effects registered to
    // this pool, not a single GPU birth. Do not invoke mid-encoder.
    bool resetForRollback();
    // On device loss: do not resurrect old GPU particles. Host must keep the
    // old gfx::Device alive while shutting this pool down, then create a fresh
    // pool against a recovered Device and re-declare effects from authoring.
    const PoolResetReport& resetReport() const {return resetReport_;}
    // Export authored definitions while this pool (even an unhealthy one)
    // still exists. Create a different GpuPoolWorld on the new healthy
    // Device and import there. No live particles or source handles survive.
    PoolRecoveryManifest exportRecoveryManifest() const;
    bool importRecoveryManifest(gfx::Device* recoveredDevice,
                                const PoolRecoveryManifest& manifest);
    bool presentationBlocked() const {
        return resetReport_.retryRequired || resetReport_.deviceLost ||
               (device_ && !device_->gpuHealthy());
    }

    // Read-only generation of this pool's resource lifetime. A native
    // callback can reject late checkpoint results after Device recreation.
    uint64_t lifecycleEpoch() const {return sourceWorldEpoch_;}
    // Host recovery must never "replace" an unhealthy Device with the same
    // physical graphics object, even if its health flag becomes true later.
    bool boundToDevice(const gfx::Device* device) const {
        return initialized_ && device_==device;
    }
    bool ready() const {return initialized_;}
    const std::string& reason() const {return reason_;}
    const PoolWorldStats& stats() const {return stats_;}
    // On-demand, no GPU readback. Reflects callbacks delivered since step().
    PoolCheckpointStats checkpointStats() const;
    size_t gpuGroupCount() const {return gpuGroups_.size();}
    bool gpuGroupSummary(size_t index,PoolGpuGroupSummary& result) const;
    // Opt-in nonblocking capture of one GPU group's current particle state.
    // Enqueue only inside an open Device graphics frame, outside encoders.
    // The callback runs on the RHI owner thread after GPU completion and
    // reports transport completeness (not freshness of a later revision).
    bool requestGpuCollisionEvents(size_t groupIndex,GpuCollisionCallback callback);
    // After primary view setup, before host CPU update. One-shot visual children only.
    size_t drainCollisionChildren(fx::ParticleSystem& particles,size_t maxChildren=32);
    void discardCollisionChildren();
    bool requestGpuCheckpoint(size_t groupIndex,
                              std::function<void(bool)> completion={});
    // Copies an existing CURRENT-revision GPU checkpoint for one pooled
    // compute group. Does not request GPU readback or allocate unbounded
    // diagnostic data. Caller chooses where/how to persist bytes.
    bool exportFreshCheckpoint(size_t groupIndex,std::vector<uint8_t>& bytes,
        size_t maxBytes=kGpuCheckpointExportMaxBytes,
        std::string* error=nullptr) const;
    std::shared_ptr<CheckpointReadbackBudget> checkpointBudget() const {
        return checkpointBudget_;
    }
    std::shared_ptr<GpuAllocationBudget> allocationBudget() const {return allocationBudget_;}
    const BatchWorld& cpuBatchWorld() const {return cpu_;}
    bool isGpuEffect(const std::string& effectName) const;
private:
    struct Binding {
        int cpuId = -1;
        size_t gpuIndex = 0;
        bool gpu = false, usesRuntimeParams = false;
        std::array<float,8> defaults{};
        InstanceParameterTable named;
        DataInterfaceBindings dataBindings;
        uint64_t revision=0;
    };
    struct Source {
        std::string effectName;
        std::array<float,8> values{};
        uint64_t bindingRevision=0;
        uint32_t generation=0;
        bool active=false, paused=false, exhausted=false;
        uint64_t token=0;
        bool gpu=false;
        size_t gpuIndex=0;
        bool transformAttached=false;
        fx::float3 position{},lastStepPosition{},direction{0,1,0};
        fx::float4 tint{1,1,1,1};
        PoolContinuousEmission continuous{};
        float accumulatedRate=0, accumulatedDistance=0, elapsed=0;
        std::vector<fx::FxHandle> cpuHandles;
        size_t cpuHandlePruneAt=64; // amortized pruning of finished handles
        fx::LiveGpuFxAppearanceState appearance;
        bool emitted=false,appearancePending=false;
        bool emissionConfigured=false;
        uint64_t emissionVersion=1;
        std::optional<fx::LiveGraphEmission> emissionOverride;
        // Original shared group plus bounded private immutable generations.
        // Only migrationGroup receives births. Prior groups drain in place.
        std::optional<size_t> migrationGroup;
        std::vector<size_t> priorProgramGroups;
        uint64_t programVersion=1;
        bool migrationStarted=false; // rollback closes on first normal frame
        std::array<float,8> rollbackProgramValues{};
    };
    struct Group {
        std::string key;
        std::unique_ptr<ComputeParticles> particles;
        bool stepOk=false; // never draw stale GPU vertices after a failed step
        // No binding or active source references the group any more (e.g.
        // its effect was redefined). Retired groups are never stepped, drawn,
        // shared or counted toward maxGpuGroups; their GPU resources are
        // released only after a device retirement token completes, and the
        // emptied slot (particles == nullptr) is reused by a later group.
        bool retired=false;
        uint64_t retireToken=0;
        bool live() const {return particles && !retired;}
        std::string collisionChild{};
        std::shared_ptr<GpuCollisionBatch> collisionInbox{}; // one completed batch, weak callback lease
        bool privateProgram=false;
        Json programSource{};
        std::optional<PoolRecoveryEffect> privateDefinition{};
        uint32_t drainProofFrames=0;
    };
    static std::optional<LiveProgramGroupSet> appearanceGroups(const Source& source)noexcept;
    static bool sourceOwnsGroup(const Source& source,size_t index)noexcept;
    std::optional<fx::LiveFxTarget> liveTarget(const Source& source) const;
    std::optional<fx::LiveGraphEmissionTarget> emissionTarget(const Source& source)const;
    std::optional<LivePoolProgramTarget> programTarget(const Source& source)const;
    std::optional<LivePoolGraphTarget> graphTarget(const Source& source)const;
    const PoolRecoveryEffect* currentProgramDefinition(const Source& source)const;
    bool migrationEligible(const Source& source)const;
    bool publishSuccessor(Source& source,uint64_t version,PoolRecoveryEffect next,const std::array<float,8>& values);
    bool drawPublishedGroups(const fx::FxFog& fog);
    void retireUnusedGroups();
    bool defineCompiled(const std::string& name,const fx::EffectDef& effect,
                        const GraphRuntimeOptions& options,
                        const InstanceParameterTable& named,
                        const DataInterfaceBindings& dataBindings = {});
    static std::string groupKey(const fx::EffectDef& effect,
                                const GraphRuntimeOptions& options,
                                uint32_t capacity);
    bool burstImpl(const std::string& effectName,fx::float3 position,
                   fx::float3 direction,fx::float4 tint,
                   const std::array<float,8>* sourceParams,uint64_t sourceToken,
                   fx::FxHandle* cpuHandle,const fx::LiveGraphEmission* birthOverride=nullptr,
                   std::optional<size_t> birthGroup=std::nullopt);
    void tickContinuous(float dt);
    void recountBindings();
    Source* getSource(PoolSourceId source);
    const Source* getSource(PoolSourceId source) const;

    const DataInterfaceRegistry* dataRegistry_=nullptr;
    DataInterfaceSampleStats dataStats_{};
    gfx::Device* device_ = nullptr;
    BatchWorld cpu_;
    PoolWorldBudgets budgets_{};
    PoolWorldStats stats_{};
    std::shared_ptr<CheckpointReadbackBudget> checkpointBudget_;
    std::shared_ptr<GpuAllocationBudget> allocationBudget_;
    std::shared_ptr<SharedSdfGpuCache> sharedSdfCache_;
    std::vector<Group> gpuGroups_;
    PoolResetReport resetReport_{};
    std::vector<uint8_t> resetAccepted_; // per GPU group, retained across retries
    std::map<std::string,Binding> bindings_;
    std::set<int> cpuDefinitionIds_; // CPU fallback ids bound at the last recount
    std::map<std::string,PoolRecoveryEffect> definitions_;
    std::vector<Source> sources_;
    std::vector<uint32_t> freeSourceSlots_;
    uint64_t sourceWorldEpoch_=0, nextBindingRevision_=1;
    uint64_t nextSourceToken_=1;
    // Round-robin dispatch start prevents persistent budget starvation when
    // several GPU groups request checkpoint captures in the same cadence.
    size_t nextGroupStart_ = 0;
    size_t nextContinuousSource_ = 0; // rotate start to avoid slot-order starvation
    bool particlePressureLatched_=false;
    bool readbackPressureLatched_=false;
    bool initialized_ = false, frameOpen_ = false, stepped_ = false, drawn_ = false;
    bool groupsDirty_ = false; // bindings/sources changed: rescan group references
    std::string reason_;
};

} // namespace aiverse::spectra
