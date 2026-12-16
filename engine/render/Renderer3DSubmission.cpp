#include "CompositeMesh.h"
#include "Renderer3D.h"
#include "RtScene.h"
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLocalFeedback.h"
#include "SunShadowCasterPages.h"
#include "VirtualShadowLocalCasterPages.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::render {

namespace {
constexpr float kPi = 3.14159265358979f;
} // namespace

// Static cache entries hold borrowed Model/Primitive pointers only. Remove
// them before the owner unloads an asset or reuses a persistent draw identity.
// These methods must be called on the renderer's submission thread, between
// drawModel calls; they do not cancel items already queued this frame.
void Renderer3D::invalidateStaticModelCache(uint64_t persistentId) {
    if (!persistentId) return;
    if (staticModelCaches_.erase(persistentId))
        ++staticModelCacheStats_.evicted;
    auto it = staticRenderPackets_.find(persistentId);
    if (it != staticRenderPackets_.end()) {
        staticRenderPacketBytes_ -= staticPacketBytes(it->second);
        staticRenderPackets_.erase(it);
        ++staticRenderPacketStats_.evicted;
    }
}

void Renderer3D::invalidateSharedMaterialState(
    const Model* model, uint64_t materialOwnerKey) {
    if (!model || !materialOwnerKey) return;
    auto it = staticMaterialOwners_.find(MaterialOwnerKey{model, materialOwnerKey});
    if (it == staticMaterialOwners_.end()) return;
    staticMaterialOwnerBytes_ -= it->second.hashes.size() * sizeof(uint64_t);
    staticMaterialOwners_.erase(it);
    ++sharedMaterialStateStats_.evicted;
}

void Renderer3D::invalidateModelCachesFor(const Model* model) {
    if (!model) return;
    if (rtScene_) rtScene_->invalidateOwner(model);
    invalidateAutomaticAoModels();
    for (auto it = rtRegistered_.begin(); it != rtRegistered_.end();)
        it = it->second.model == model ? rtRegistered_.erase(it) : std::next(it);
    for(auto it=windDebugMaterials_.begin();it!=windDebugMaterials_.end();){
        if(it->first==model||it->second.model==model)it=windDebugMaterials_.erase(it);else ++it;
    }
    for (auto it = staticMaterialOwners_.begin(); it != staticMaterialOwners_.end();) {
        if (it->first.model == model) {
            staticMaterialOwnerBytes_ -= it->second.hashes.size() * sizeof(uint64_t);
            it = staticMaterialOwners_.erase(it);
            ++sharedMaterialStateStats_.evicted;
        } else ++it;
    }
    if (staticModelEligibility_.erase(model))
        ++staticEligibilityStats_.evicted;
    // Compare pointer identity only, never dereference a model being released.
    for (auto it = staticModelCaches_.begin(); it != staticModelCaches_.end();) {
        if (it->second.cache.model == model) {
            it = staticModelCaches_.erase(it);
            ++staticModelCacheStats_.evicted;
        } else ++it;
    }
    for (auto it = staticRenderPackets_.begin(); it != staticRenderPackets_.end();) {
        if (it->second.draw.model == model) {
            staticRenderPacketBytes_ -= staticPacketBytes(it->second);
            it = staticRenderPackets_.erase(it);
            ++staticRenderPacketStats_.evicted;
        } else ++it;
    }
    // A mixed-model command layout borrows every source Model pointer.
    // Asset unload must not leave any of those pointers in a layout cache.
    retireIndirectLayoutsFor(model);
}

bool Renderer3D::appendGraphImageRoots(const Model& model,std::vector<std::span<const Material>>& roots)const{
    // Capture callbacks may retain additional external roots. Do not infer
    // that they are finished merely because there are no current items.
    if(capture_||modelPacketTap_||geometryPacketTap_)return false;
    for(const auto& item:modelItems_)if(item.model==&model)return false;
    for(const auto& command:modelSubmitted_)if(command.source.model==&model)return false;
    for(const auto& image:model.images){
        if(image.proceduralGraphImage&&!image.proceduralGraphRetired&&image.tex.valid()&&
           gpuMaterialResources_.referencesTexture(image.tex))return false;
    }
    for(const auto& [id,packet]:staticRenderPackets_){(void)id;
        if(packet.draw.model==&model&&!packet.materialsSnapshot.empty())roots.emplace_back(packet.materialsSnapshot);
    }
    for(const auto& [key,entry]:windDebugMaterials_){(void)key;
        if(entry.model==&model&&!entry.materials.empty())roots.emplace_back(entry.materials);
    }
    return true;
}
bool Renderer3D::canDetachCompletedGraphImageReplay()const noexcept{
    return !capture_&&!modelPacketTap_&&!geometryPacketTap_;
}
bool Renderer3D::detachCompletedGraphImageReplay()noexcept{
    if(!canDetachCompletedGraphImageReplay())return false;
    // This discards CPU replay/diagnostic references, not submitted GPU work.
    // The existing image retirement queue still fences all previous use.
    discardSceneSubmission();
    detachSceneCpuReplayReferences();
    return true;
}

bool Renderer3D::detachCompletedSunVsmViewReplay()noexcept{
    if(!dev_||!dev_->gpuHealthy()||!canDetachCompletedGraphImageReplay()||
       !modelSubmissionMainEncoded_||post_||sunVsmColourPass_||sunVsmCasterCollecting_||
       !geometryMainView_||auxiliaryModelPass_||probeBakePass_||rayTracingSceneEnabled())return false;
    // The host certifies all external readers and post encoders are done.
    // Clear the same CPU submission roots as broad detachment without
    // suspending the page owner or revoking the primary publication.
    discardSceneCpuSubmission();
    detachSceneCpuReplayReferences();
    resetAoReplay();
    return true;
}

void Renderer3D::detachSceneCpuReplayReferences()noexcept{
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    modelSubmitted_.clear();trackedModels_.fill(nullptr);trackedModelCount_=0;
    modelSubmissionTruncated_=true;modelSubmissionMainEncoded_=false;
    gpuMaterialResources_.reset();gpuEncodedBatches_.clear();gpuEncodedCovered_.clear();
    gpuModelCommandsReady_=false;gpuBatchPlan_.signature.clear();gpuBatchPlan_.groups.clear();
    lastItem_=nullptr;
}

void Renderer3D::setPresentationTime(float seconds) {
    if(!std::isfinite(seconds))throw std::invalid_argument("nonfinite presentation time");
    presentationTime_=seconds;
}

void Renderer3D::beginScene(const Camera& cam, int fbW, int fbH) {
    strataMetalIcbRequests_.clear();
    sunVsmColourRequested_=sunVsmColourPass_=false;sunVsmLightingStats_={};
    sunVsmFixedTerrainBase_=false;
    localVsmFeedbackEpoch_=0;localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFaceBudget_=16;
    localVsmCasterRequested_=localVsmOnly_=false;localVsmLumaSources_.reset();localVsmLumaGeometryRevision_=0;
    localVsmSurfaceRequested_=false;localVsmSurfaceStats_={};
    if(localVsmCasterPages_)localVsmCasterPages_->begin();
    sunVsmFeedbackEpoch_=0;sunVsmFeedbackPrepared_=false;sunVsmSourceBounds_={};sunVsmAudience_={};sunVsmAudienceChanged_=false;
    sunVsmSecondaryDemand_.reset();
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackBounds_={};
    sunVsmSecondaryFeedbackAudience_={};sunVsmSecondaryFeedbackEpoch_=0;sunVsmSecondaryFeedbackPrepared_=false;
    sunVsmBorrowRequested_=false;sunVsmBorrowed_.reset();sunVsmBorrowOwner_=sunVsmBorrowEpoch_=0;
    sunVsmBorrowChecked_=sunVsmBorrowMatched_=false;
    sunVsmCasterRequested_=sunVsmCasterCollecting_=false;sunVsmCasterEpoch_=sunVsmAlphaEpoch_=0;sunVsmSplitRequested_=false;sunVsmPageJobs_=kSunVsmMaxPageJobs;
    if(sunVsmCasterPages_)sunVsmCasterPages_->begin();
    rippleSchedulerLoad_={};waterGovernorBudget_={};
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    customSpotShadow_.clear();customPlanarMirror_.clear();customAuxiliaryStats_={};
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    visibilityMask_ = ~0u;
    if(dev_)checkGpuDevice(*dev_);
    // Atlas identity is per VIEW, never inherited by a different camera.
    dynamicGiAtlas_={};
    // Query backend-confirmed GPU completion before allocating new targets;
    // this is nonblocking and never guesses an N-frame CPU delay.
    if (dev_) collectCompletedObjectMotion(dev_->gpuCompletedFence());
    static const bool enablePersistentScene = [] {
        const char* value = std::getenv("AIVERSE_PERSISTENT_GPU_SCENE");
        return value && std::strcmp(value, "1") == 0;
    }();
    persistentSceneEnabled_ = enablePersistentScene;
    if (persistentSceneEnabled_) ++persistentSceneEpoch_;
    static const bool enableCpuStaticCache = [] {
        const char* value = std::getenv("AIVERSE_PERSISTENT_CPU_MODEL_CACHE");
        return value && std::strcmp(value, "1") == 0;
    }();
    staticModelCacheEnabled_ = enableCpuStaticCache;
    staticModelCacheStats_ = {};
    static const bool enablePackets = [] {
        const char* value = std::getenv("AIVERSE_PERSISTENT_CPU_PACKETS");
        return value && std::strcmp(value, "1") == 0;
    }();
    staticRenderPacketsEnabled_ = enablePackets;
    // A separate opt-in for pooled static geometry sorting. It uses existing
    // CPU MDI submission and honors the global MDI disable/safety flags.
    static const bool enableStaticCrossModelBatches = [] {
        const char* value = std::getenv("AIVERSE_STATIC_CROSS_MODEL_BATCHES");
        return value && std::strcmp(value, "1") == 0;
    }();
    // Studio may explicitly opt a single Scene viewport in/out without
    // changing the process env or the Game view. Re-evaluate at each
    // beginScene (the view boundary), not during individual draw calls.
    staticCrossModelBatchesEnabled_ =
        staticCrossModelBatchMode_ == StaticCrossModelBatchMode::Enable ||
        (staticCrossModelBatchMode_ == StaticCrossModelBatchMode::Environment &&
         enableStaticCrossModelBatches);
    // Every policy is resolved at the view/scene boundary, not from the
    // inner draw loop. The defaults exactly preserve the old env semantics.
    static const bool envLayoutCacheEnabled = [] {
        const char* flag = std::getenv("AIVERSE_MDI_LAYOUT_CACHE");
        return !flag || (std::strcmp(flag, "off") != 0 &&
                         std::strcmp(flag, "0") != 0);
    }();
    static const bool envGeometrySortEnabled = [] {
        const char* flag = std::getenv("AIVERSE_MDI_GEOMETRY_SORT");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    mdiLayoutCacheEnabled_ =
        mdiLayoutCacheMode_ == CpuMdiPolicyMode::Enable ||
        (mdiLayoutCacheMode_ == CpuMdiPolicyMode::Environment && envLayoutCacheEnabled);
    mdiGeometrySortRequested_ =
        mdiGeometrySortMode_ == CpuMdiPolicyMode::Enable ||
        (mdiGeometrySortMode_ == CpuMdiPolicyMode::Environment &&
         envGeometrySortEnabled);
    // Adaptive feedback affects only the Stage 17 static pooled sort, not
    // ordinary CPU MDI or the separate GPU-authored ICB path.
    static const bool enableCpuMdiAdaptive = [] {
        const char* value = std::getenv("AIVERSE_CPU_MDI_ADAPTIVE");
        return value && std::strcmp(value, "1") == 0;
    }();
    static const double cpuMdiMaxUsPerCommand = [] {
        const char* value = std::getenv("AIVERSE_CPU_MDI_MAX_US_PER_COMMAND");
        if (!value || !*value) return 25.0; // conservative, tunable experiment
        char* end = nullptr;
        const double parsed = std::strtod(value, &end);
        return end != value && *end == '\0' &&
            std::isfinite(parsed) && parsed >= 1.0 && parsed <= 1000.0
            ? parsed : 25.0;
    }();
    cpuMdiAdaptiveEnabled_ = staticCrossModelBatchesEnabled_ &&
        (cpuMdiAdaptiveMode_ == CpuMdiPolicyMode::Enable ||
         (cpuMdiAdaptiveMode_ == CpuMdiPolicyMode::Environment &&
          enableCpuMdiAdaptive));
    cpuMdiAdaptiveBudgetUs_ = cpuMdiAdaptiveBudgetOverrideUs_ > 0.0
        ? cpuMdiAdaptiveBudgetOverrideUs_ : cpuMdiMaxUsPerCommand;
    cpuMdiPageStats_ = {};
    if (cpuMdiAdaptiveEnabled_) {
        ++cpuMdiPageEpoch_;
        // Track shared pages only while their allocation is live/recent.
        // Weak lifetime prevents address-reuse from inheriting old costs.
        if (cpuMdiPageEpoch_ % 64u == 0u) {
            for (auto it = cpuMdiPages_.begin(); it != cpuMdiPages_.end();) {
                if (it->second.lifetime.expired() ||
                    (cpuMdiPageEpoch_ > it->second.seen &&
                     cpuMdiPageEpoch_ - it->second.seen > 128u)) {
                    it = cpuMdiPages_.erase(it);
                    ++cpuMdiPageStats_.evicted;
                } else ++it;
            }
        }
    }
    staticRenderPacketStats_ = {};
    staticEligibilityStats_ = {};
    sharedMaterialStateStats_ = {};
    if (staticRenderPacketsEnabled_) {
        ++staticMaterialOwnerEpoch_;
        if ((staticMaterialOwnerEpoch_ % 64u) == 0u) {
            for (auto it = staticMaterialOwners_.begin();
                 it != staticMaterialOwners_.end();) {
                if (staticMaterialOwnerEpoch_ > it->second.seen + 128u) {
                    staticMaterialOwnerBytes_ -= it->second.hashes.size() * sizeof(uint64_t);
                    it = staticMaterialOwners_.erase(it);
                    ++sharedMaterialStateStats_.evicted;
                } else ++it;
            }
        }
    }
    if (staticModelCacheEnabled_ || staticRenderPacketsEnabled_) {
        ++staticEligibilityEpoch_;
        // Memo is model-scoped, not per visible entity; keep entries alive
        // across transient Scene/Game viewports and prune abandoned assets.
        if ((staticEligibilityEpoch_ % 64u) == 0u) {
            for (auto it = staticModelEligibility_.begin();
                 it != staticModelEligibility_.end();) {
                if (staticEligibilityEpoch_ > it->second.seen + 128u) {
                    it = staticModelEligibility_.erase(it);
                    ++staticEligibilityStats_.evicted;
                } else ++it;
            }
        }
    }
    if (staticRenderPacketsEnabled_) {
        ++staticRenderPacketEpoch_;
        // Bound packet templates by retiring long-unseen object identities.
        // The grace period protects alternating Scene/Game viewports.
        if ((staticRenderPacketEpoch_ % 64u) == 0u) {
            for (auto it = staticRenderPackets_.begin(); it != staticRenderPackets_.end();) {
                if (it->second.seen + 4 < staticRenderPacketEpoch_) {
                    staticRenderPacketBytes_ -= staticPacketBytes(it->second);
                    it = staticRenderPackets_.erase(it);
                    ++staticRenderPacketStats_.evicted;
                } else ++it;
            }
        }
    }
    if (staticModelCacheEnabled_) {
        ++staticModelCacheEpoch_;
        // Bounded persistent memory. Delayed removal tolerates alternating
        // Scene/Game viewports and temporary invisibility without rebuilding.
        if ((staticModelCacheEpoch_ % 64u) == 0u) {
            for (auto it = staticModelCaches_.begin(); it != staticModelCaches_.end();) {
                if (it->second.seen + 4 < staticModelCacheEpoch_) {
                    it = staticModelCaches_.erase(it);
                    ++staticModelCacheStats_.evicted;
                } else ++it;
            }
        }
    }
    bakedLightmapped_ = bakedCountLm_; bakedProbed_ = bakedCountPr_; bakedCountLm_ = bakedCountPr_ = 0;   // agent-lightbake
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if(graphEpoch_ < 0) graphEpoch_ = now;
    graphTime_ = presentationTime_>=0?presentationTime_:float(now - graphEpoch_);
    sceneW_ = fbW; sceneH_ = fbH; // viewport of the main pass (screen or an offscreen target of this size)
    float aspect = fbH > 0 ? float(fbW) / float(fbH) : 1.0f;
    viewProj_ = cam.proj(aspect, dev_->info().clipDepthZeroToOne) * cam.view();
    invViewProj_ = viewProj_.inverse();
    camPos_ = cam.eye();
    camFwd_ = normalize(cam.target - camPos_);
    cam_ = cam;
    ssrThisFrame_ = false;
    captureTransferStats_={};
    macroSlabCaptureReady_=false;macroSlabDraws_=0;
    reflectionPlaneValid_ = false;
    reflectionPlaneY_ = 0.f;
    opaqueAoGeometryProvider_={};opaqueAoGpuGeometryProvider_={};
    resetAutomaticOpaqueAoGeometry();automaticAoCaptureAllowed_=true;
    items_.clear(); meshSnapshots_.clear(); lines_.clear(); tris_.clear(); custom_.clear(); sunVsmRoadOverlayCount_=sunVsmGroundOverlayCount_=sunVsmGameplayOverlayCount_=0; customOpaque_.clear(); customShadow_.clear(); customFeedback_.clear();
    customCaptureDemand_=customCaptureTaken_=false;
    customAoReplays_.clear();customAoCertifiedOpaque_=0;customAoReplayFailed_=false;
    motionReactiveDraws_.clear();
    displayDraws_.clear(); // per-scene extensions register after beginScene
    modelItems_.clear(); jointData_.clear(); morphData_.clear(); modelStats_ = {};
    macroTileDemandCollector_.clear(); // never carry another view's demands
    const char* autoDetail=std::getenv("AIVERSE_MACRO_AUTO_DETAIL");
    macroAutoDetail_=autoDetail&&std::strcmp(autoDetail,"1")==0;
    const char* surfaceRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY");
    setMacroSurfaceRay(surfaceRay&&std::strcmp(surfaceRay,"1")==0);
    const char* adaptiveRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY_ADAPTIVE");
    setMacroSurfaceRayAdaptive(adaptiveRay&&std::strcmp(adaptiveRay,"1")==0);
    const char* temporalRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY_TEMPORAL");
    setMacroSurfaceRayTemporal(temporalRay&&std::strcmp(temporalRay,"1")==0);
    const char* historyRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY_HISTORY");
    setMacroSurfaceRayHistory(historyRay&&std::strcmp(historyRay,"1")==0);
    macroSurfaceRayMainPass_=false;macroSurfaceRayWidth_=macroSurfaceRayHeight_=0;
    std::fill(macroInspectedTiers_.begin(),macroInspectedTiers_.end(),std::array<uint64_t,4>{});
    macroRefusals_.clear();macroDetailDraws_={};macroThinDetailDraws_={};macroGranularDetailDraws_={};macroWindDetailDraws_={};macroTemporalStamp_={};macroTemporalIdentityStamp_={};macroRigidMotion_={};macroTemporalTracking_=false;macroPortableReplaySeen_=false;
    macroReceiverFrame_={};macroReceiverSources_.clear();macroReceiverMrtPass_=nullptr;
    macroSelectedCommands_.clear();macroTileActiveViewEpoch_=0;macroLocalTileStats_={};
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markupOpaqueRequest_={};markupOpaqueResult_.reset();
    markupReactiveRequest_={};markupReactiveResult_.reset();
#endif
    macroOpaqueTilePass_={};macroOpaqueTileSampleBudget_=0;macroOpaqueTileMaxJobs_=0;
    macroLocalTilesRequested_=false;macroOpaqueTileOrder_=macro::ScreenTileOrder::Scanline;
    macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    if (rtScene_) beginRayTracingFrame();   // ray tracing sources + pose jobs of this scene (drawModel, addRayTracingSource)
    strataPreviewStats_ = {}; // diagnostic preflight never persists across scenes
    strataDiagnosticViewFrame_=dev_?dev_->frameSerial():0;
    maintainIndirectLayoutCaches(); // prune unused layouts even in empty scenes
    modelDrawInvocation_=0; // frame-scoped Renderer3D source instance IDs
    trackedModels_.fill(nullptr);
    trackedModelCount_=0;
    modelSubmitted_.clear();
    modelSubmissionTruncated_=false;
    modelSubmissionMainEncoded_=false;
    // Explicit diagnostic/native-size opt-in for existing hosts. No local
    // scene composition is enabled; never change resolution or depth here.
    if(const char* demand=std::getenv("AIVERSE_MACRO_TILE_DEMANDS");demand&&std::strcmp(demand,"1")==0)
        beginMacroTileDemandCollection();
    lodDebugSample_ = {}; // selected instance is tracked per viewport beginScene
    modelLodReport_.clear(); // per-draw LOD report is per beginScene too
    // ModelItem pointers are valid only within this scene; never reuse their
    // material identity across frames, asset reloads or another viewport.
    materialStateIds_.clear();
    materialHashCandidates_.clear();
    materialRepresentatives_.clear();
    materialItemIds_.clear();
    geometryStats_ = {}; profile_ = {}; geometryMainView_ = true;
    Camera shadowCamera = cam; shadowCamera.jitter = {};
    computeShadowMatrix(shadowCamera, aspect);
    computeFarShadowMatrix(shadowCamera);
    geometryShadowSize_=shadowSize_;
    lights.begin(cam, aspect);
    // A probe bake this frame needs the models around the probes, not only those the camera sees.
    probeCaptureKeep_ = false;
    if (reflectionProbesEnabled_ && probeBakeDelay_ <= 0 && dev_) {
        for (size_t i = 0; i < reflectionProbes_.size(); ++i) {
            if (i >= probeDirty_.size() || !probeDirty_[i] || !reflectionProbes_[i].enabled) continue;
            const ReflectionProbe& p = reflectionProbes_[i];
            const float3 e = p.boxMax - p.boxMin;
            const float m = std::max(std::max(e.x, e.y), e.z);
            const float3 lo = p.boxMin - float3{m, m, m}, hi = p.boxMax + float3{m, m, m};
            probeCaptureMin_ = probeCaptureKeep_ ? min3(probeCaptureMin_, lo) : lo;
            probeCaptureMax_ = probeCaptureKeep_ ? max3(probeCaptureMax_, hi) : hi;
            probeCaptureKeep_ = true;
        }
    }
}

void Renderer3D::discardSceneSubmission() noexcept {
    strataMetalIcbRequests_.clear();
    strataDiagnosticViewFrame_=0;
    sunVsmColourRequested_=sunVsmColourPass_=false;sunVsmLightingStats_={};
    sunVsmFixedTerrainBase_=false;
    sunVsmCasterRequested_=sunVsmCasterCollecting_=false;sunVsmCasterEpoch_=sunVsmAlphaEpoch_=0;sunVsmSplitRequested_=false;sunVsmPageJobs_=kSunVsmMaxPageJobs;
    localVsmFeedbackEpoch_=0;localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFaceBudget_=16;
    localVsmCasterRequested_=localVsmOnly_=false;localVsmLumaSources_.reset();localVsmLumaGeometryRevision_=0;
    localVsmSurfaceRequested_=false;localVsmSurfaceStats_={};
    if(localVsmCasterPages_)localVsmCasterPages_->suspend();
    sunVsmFeedbackEpoch_=0;sunVsmFeedbackPrepared_=false;sunVsmSourceBounds_={};sunVsmAudience_={};sunVsmAudienceChanged_=false;
    sunVsmSecondaryDemand_.reset();
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackBounds_={};
    sunVsmSecondaryFeedbackAudience_={};sunVsmSecondaryFeedbackEpoch_=0;sunVsmSecondaryFeedbackPrepared_=false;
    sunVsmBorrowRequested_=false;sunVsmBorrowed_.reset();sunVsmBorrowOwner_=sunVsmBorrowEpoch_=0;
    sunVsmBorrowChecked_=sunVsmBorrowMatched_=false;
    if(sunVsmCasterPages_)sunVsmCasterPages_->suspend();
    discardSceneCpuSubmission();
}

void Renderer3D::discardSceneCpuSubmission() noexcept {
    opaqueAoGeometryProvider_={};opaqueAoGpuGeometryProvider_={};
    resetAutomaticOpaqueAoGeometry();
    dynamicGiAtlas_={};
    heightField_={};
    items_.clear(); meshSnapshots_.clear();lines_.clear();tris_.clear();
    custom_.clear();sunVsmRoadOverlayCount_=sunVsmGroundOverlayCount_=sunVsmGameplayOverlayCount_=0;customOpaque_.clear();customShadow_.clear();customFeedback_.clear();
    customAoReplays_.clear();customAoCertifiedOpaque_=0;customAoReplayFailed_=false;
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    customSpotShadow_.clear();customPlanarMirror_.clear();customAuxiliaryStats_={};
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    motionReactiveDraws_.clear();
    displayDraws_.clear();
    modelItems_.clear();jointData_.clear();morphData_.clear();
    std::fill(macroInspectedTiers_.begin(),macroInspectedTiers_.end(),std::array<uint64_t,4>{});
    macroTileDemandCollector_.clear();macroAutoDetail_=false;macroRefusals_.clear();macroDetailDraws_={};macroThinDetailDraws_={};macroGranularDetailDraws_={};macroWindDetailDraws_={};
    macroTemporalStamp_={};macroTemporalIdentityStamp_={};macroRigidMotion_={};macroTemporalTracking_=false;macroPortableReplaySeen_=false;
    setMacroSurfaceRay(false);setMacroSurfaceRayAdaptive(false);setMacroSurfaceRayTemporal(false);setMacroSurfaceRayHistory(false);
    macroSurfaceRayMainPass_=false;macroSurfaceRayWidth_=macroSurfaceRayHeight_=0;
    macroReceiverFrame_={};macroReceiverSources_.clear();macroReceiverMrtPass_=nullptr;
    macroSelectedCommands_.clear();macroTileActiveViewEpoch_=0;macroLocalTileStats_={};
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markupOpaqueRequest_={};markupOpaqueResult_.reset();
    markupReactiveRequest_={};markupReactiveResult_.reset();
#endif
    macroOpaqueTilePass_={};macroOpaqueTileSampleBudget_=0;macroOpaqueTileMaxJobs_=0;
    macroLocalTilesRequested_=false;macroOpaqueTileOrder_=macro::ScreenTileOrder::Scanline;
    macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    materialStateIds_.clear();materialHashCandidates_.clear();
    materialRepresentatives_.clear();materialItemIds_.clear();
    modelStats_={};geometryStats_={};
}

void Renderer3D::drawMeshSnapshot(const Mesh& mesh,const mat4& model,float4 color,
        uint32_t flags,float specular,float emissive) {
    meshSnapshots_.push_back(mesh);
    drawMesh(meshSnapshots_.back(),model,color,flags,specular,emissive);
}
void Renderer3D::drawMesh(const Mesh& m, const mat4& model, float4 color, uint32_t flags, float specular, float emissive) {
    items_.push_back({&m, model, color, flags, specular, emissive});
    // Specialized water/selection draw variants carry extra state that a
    // plain mesh packet cannot replay; skip those until their own packets exist.
    // A NEREID cascade sheet is a plain drawMesh (no ripple/wake/hydraulic
    // state), so its Mesh packet with the original flags replays exactly.
    const bool plainWater=(flags&kDrawNereidCascade)!=0;
    if(geometryPacketTap_ && !suppressGeometryTap_ &&
       (!(flags&kDrawWaterSurface) || plainWater))
        geometryPacketTap_({CameraGeometryCommand::Kind::Mesh,&m,model,
                            color,flags & ~detail::kCompositeMainView,specular,emissive});
}
void Renderer3D::drawNereidRippleMesh(const Mesh& mesh,const mat4& model,
        float4 color,float specular,float refraction,
        const std::array<float4,16>& ripples,
        uint32_t firstIndex,uint32_t indexCount,
        const std::array<float4,16>& wakeShapes,float4 wind,
        float4 hydraulics,float4 rapidColor,NereidFlowBinding flow,NereidRangeBounds bounds,NereidRippleSelectionQuery rippleSelection,float discMorph) {
    if(!flow.validForReplay())return;
    discMorph=std::isfinite(discMorph)?std::clamp(discMorph,0.f,1.f):0.f;
    if(color.w>=.99f||indexCount||firstIndex||bounds.valid)discMorph=0.f;
    if(rippleSelection.deferred&&!rippleSelection.canDefer())rippleSelection.deferred=false;
    drawMesh(mesh,model,color,kDrawNoCastShadow|kDrawWaterSurface,
             specular,refraction);
    if(geometryPacketTap_ && !suppressGeometryTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Water;
        packet.mesh=&mesh;packet.world=model;packet.tint=color;
        packet.flags=kDrawNoCastShadow|kDrawWaterSurface;
        packet.specular=specular;packet.emissive=refraction;
        packet.ripples=ripples;packet.wakes=wakeShapes;packet.wind=wind;
        packet.hydraulics=hydraulics;packet.rapidColor=rapidColor;
        packet.waterFlow=flow;
        packet.waterBounds=bounds;
        packet.rippleSelection=rippleSelection;
        packet.waterDiscMorph=discMorph;
        packet.firstIndex=firstIndex;packet.indexCount=indexCount;
        geometryPacketTap_(packet);
    }
    if(!items_.empty()) {
        items_.back().waterRipples=ripples;
        items_.back().waterWakeShapes=wakeShapes;
        items_.back().waterWind=wind;
        items_.back().waterHydraulics=hydraulics;
        items_.back().waterRapidColor=rapidColor;
        items_.back().waterFlow=std::move(flow);
        items_.back().waterBounds=bounds;
        items_.back().rippleSelection=std::move(rippleSelection);
        items_.back().waterDiscMorph=discMorph;
        items_.back().waterFirstIndex=firstIndex;
        items_.back().waterIndexCount=indexCount;
        // Opaque draws and hosts without the optional program cannot defer.
        if(color.w>=.99f||!nereidRippleSelectionRequested())
            materializeDeferredRipplePacket(items_.back());
    }
}

void Renderer3D::line(float3 a, float3 b, uint32_t c) {
    lines_.push_back({a,c});lines_.push_back({b,c});
    if(geometryPacketTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Line;
        packet.a=a;packet.b=b;packet.rgba=c;
        geometryPacketTap_(packet);
    }
}
void Renderer3D::triangle(float3 a, float3 b, float3 c, uint32_t col) {
    tris_.push_back({a,col});tris_.push_back({b,col});tris_.push_back({c,col});
    if(geometryPacketTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Triangle;
        packet.a=a;packet.b=b;packet.c=c;packet.rgba=col;
        geometryPacketTap_(packet);
    }
}

void Renderer3D::quadXZ(float3 a, float3 b, float w, uint32_t c, float y) {
    float3 d = b - a; d.y = 0;
    float len = length(d);
    if (len < 1e-5f) return;
    float3 side = float3{-d.z, 0, d.x} * (w * 0.5f / len);
    a.y = b.y = y;
    triangle(a - side, b - side, b + side, c);
    triangle(a - side, b + side, a + side, c);
}

void Renderer3D::circleXZ(float3 c, float r, uint32_t col, int seg, float y) {
    for (int i = 0; i < seg; ++i) {
        float a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
        line({c.x + std::cos(a0) * r, y, c.z + std::sin(a0) * r}, {c.x + std::cos(a1) * r, y, c.z + std::sin(a1) * r}, col);
    }
}

} // namespace aiverse::render
