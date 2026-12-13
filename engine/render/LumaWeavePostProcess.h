// Explicit material-aware LumaWeave HDR integration.
// Wrap any existing PostProcess (PostFx or ScreenLighting) without replacing
// its HDR/tone-map pipeline. The host MUST supply a per-frame material buffer:
// RGB = linear diffuse baseColor, alpha = metallic (0..1), full scene size.
// Without a genuine material buffer, LumaWeave is NOT composited: do not fake
// albedo by sampling the already-lighted HDR scene color.
// Exclusivity: this wrapper refuses to add direct light if the original
// LightSystem also contains dynamic lights or active static point direct light.
// Explicit exception, setStaticGridComposition(true): the host guarantees that
// the static grid's lights and Luma's sources are disjoint sets (e.g. a baked
// museum grid plus a region of moving Luma lights); Luma then adds its own
// sources on top of the grid-lit scene. Dynamic legacy lights still conflict.
// Default Renderer3D/LightSystem behaviour is untouched until a host opts in.
#pragma once
#include "Renderer3D.h"
#include "Lights.h"
#include "LumaWeaveQuality.h"
#include "LumaWeaveAdaptiveBudget.h"
#include "LumaWeaveHdrCompositeShader.h"
#include "LumaWeaveTextureRetirement.h"
#include "LumaWeaveGpuPacket.h"
#include "LumaCheckedViewDemand.h"
#include "RtReflections.h"
#include "LumaWeaveHybridViewRuntime.h"
#include "LumaWeaveHybridBackendPolicy.h"
#include "LumaWeaveHybridNativeBatch.h"
#include "LumaWeaveHybridAoOwner.h"
#include "LumaWeaveHybridAoComposite.h"
#include "LumaWeaveHybridAoGpuGeometryOwner.h"
#include "LumaWeaveHybridAoRegionalOwner.h"
#include "LumaWeaveHybridAoNativeDiagnostic.h"
#include "LumaWeaveHybridAoNativeAssist.h"
#include <functional>
#include <utility>
#include <cstring>
#include "LumaWeaveHybridCompositeBridge.h"
#include <memory>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace aiverse::render {

class LumaWeavePostProcess final : public PostProcess {
public:
    struct FrameStats {
        bool eligible=false,exclusive=false,composited=false,reusedPrevious=false;
        bool legacyConflict=false,materialMissing=false,gpuBusy=false;
        bool surfaceAvailable=false,materialShaded=false;
        bool checkedReceiversRequested=false,checkedReceiversComplete=false;
        bool gpuCasterCompositionEncoded=false; // GPU-gated, not native success until status readback
        bool objectVelocity=false; // PRISMA object velocity fed the temporal history
        bool idle=false;           // eligible, but no published source: nothing to add
        LumaWeaveDecision quality{};
        LumaWeaveScreenMetal::Submission submission{};
        LumaWeaveScreenMetal::Completion lastGpuCompletion{};
    };

    LumaWeavePostProcess(PostProcess& downstream,LightSystem& legacy)
        :downstream_(downstream),legacy_(legacy) {}
    LumaWeavePostProcess(const LumaWeavePostProcess&)=delete;
    LumaWeavePostProcess& operator=(const LumaWeavePostProcess&)=delete;
    ~LumaWeavePostProcess() override {(void)shutdown();}

    bool initialize(gfx::Device& dev) {
        if(!shutdown())return false;
        // Ultra's history/sampling limits plus the Exact tier's full-resolution,
        // full-candidate admission (each tier still caps itself in choose()).
        auto limits=LumaWeaveQualityPolicy::settingsFor(LumaWeaveQuality::Ultra);
        const auto exact=LumaWeaveQualityPolicy::settingsFor(LumaWeaveQuality::Exact);
        limits.maxPixels=exact.maxPixels;
        limits.maxCandidateEvaluations=exact.maxCandidateEvaluations;
        limits.exact=true;
        if(!producer_.initialize(dev,limits))
            return false;
        gfx::ShaderDesc sd;
        sd.msl=AIVERSE_MSL_LUMAWEAVE_HDR_COMPOSITE;
        sd.glslVertex=luma_vk::kComposeVS;sd.glslFragment=luma_vk::kComposeFS;
        sd.textureSlots=4;sd.uniformSlots=1;
        sd.linearTarget=true;
        sd.label="LumaWeave explicit HDR direct compositor";
        const auto shader=dev.createShader(sd);
        if(!shader.valid()){producer_.shutdown();return false;}
        gfx::PipelineDesc pipe;
        pipe.shader=shader;
        pipe.attrs[0]={0,gfx::VertexFormat::Float2,0};
        pipe.attrCount=1;pipe.stride=8;
        pipe.indexType=gfx::IndexType::None;
        pipe.cull=gfx::CullMode::None;
        // Alpha=0: ONE / ONE_MINUS_SRC_ALPHA adds RGB and preserves scene alpha.
        pipe.blend=gfx::BlendMode::Premultiplied;
        pipe.depthTest=pipe.depthWrite=false;
        pipe.colorFormat=gfx::PixelFormat::RGBA16F;
        pipe.label="LumaWeave linear direct diffuse additive layer";
        const auto pipeline=dev.createPipeline(pipe);
        if(!pipeline.valid()){
            dev.destroyShader(shader);
            producer_.shutdown();return false;
        }
        const float vertices[]={-1,-1,3,-1,-1,3};
        gfx::BufferDesc bd;
        bd.type=gfx::BufferType::Vertex;
        bd.usage=gfx::Usage::Immutable;
        bd.size=sizeof(vertices);bd.data=vertices;
        bd.label="LumaWeave fullscreen triangle";
        const auto vb=dev.createBuffer(bd);
        if(!vb.valid()){
            dev.destroyPipeline(pipeline);dev.destroyShader(shader);
            producer_.shutdown();return false;
        }
        dev_=&dev;shader_=shader;pipeline_=pipeline;vertex_=vb;
        return true;
    }

    // AO-only wrapper: no Luma direct-light producer, no ownership of
    // legacy lights. The downstream HDR/tone-map pipeline stays intact.
    bool initializeSoftwareAoOnly(gfx::Device& dev,std::string* diagnostic=nullptr) {
        if(diagnostic)diagnostic->clear();
        if(!hybrid::hybridAoCompositeBackend(dev)){
            if(diagnostic)*diagnostic="HDR compute backend unavailable";
            return false;
        }
        if(!shutdown()){
            if(diagnostic)*diagnostic="previous AO resources not retired";
            return false;
        }
        const auto pipeline=hybrid::createHybridAoComposite(dev);
        if(!pipeline.valid()){
            if(diagnostic)*diagnostic="guided diffuse composite pipeline: "+dev.lastError();
            return false;
        }
        dev_=&dev;nativeAoCompositePipeline_=pipeline;aoOnly_=true;return true;
    }

    // Host must prove full graphics GPU idle before releasing the remaining
    // ACTIVE program/targets. An uncollected retired texture is never freed
    // just because the compute readback completed or CPU frames advanced.
    bool shutdown() {
        // Even a fully completed Luma compute callback does not prove that
        // the last material receiver or additive HDR graphics pass finished.
        if(!graphicsUse_.canRelease(dev_?lumaWeaveCompletedFence(*dev_):0))
            return false;
        if(retiredTextures_.pendingCount() || producer_.pendingRetiredTextures())
            return false;
        if(!nativeAoOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !nativeAoTemporalOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !nativeAoRigidMotionOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !softwareAoOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !aoGeometryRing_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !aoGpuGeometryOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !aoRegionalOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !nativeOpaqueOwner_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !nativeDiagnostic_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0)||
           !nativeAssist_.canShutdown(dev_?lumaWeaveCompletedFence(*dev_):0))return false;
        if(!producer_.shutdown())return false;
        nativeAoOwner_.shutdown(dev_?lumaWeaveCompletedFence(*dev_):0);
        nativeAoTemporalOwner_.shutdownAfterGpuIdle();nativeAoRigidMotionOwner_.shutdownAfterGpuIdle();softwareAoOwner_.shutdownAfterGpuIdle();aoGeometryRing_.shutdownAfterGpuIdle();aoGpuGeometryOwner_.shutdownAfterGpuIdle();aoRegionalOwner_.shutdownAfterGpuIdle();nativeAssist_.shutdownAfterGpuIdle();nativeDiagnostic_.shutdownAfterGpuIdle();nativeOpaqueOwner_.shutdownAfterGpuIdle();
        nativeAssistAdaptive_.reset(dev_);
        cancelHybridNativeAo();nativeAoFrame_=0;
        if(dev_&&nativeAoCompositePipeline_.valid())dev_->destroyCompute(nativeAoCompositePipeline_);
        nativeAoCompositePipeline_={};
        if(dev_) {
            if(vertex_.valid())dev_->destroyBuffer(vertex_);
            if(composeDepth_.valid())dev_->destroyTexture(composeDepth_);
            if(materialTarget_.valid())dev_->destroyTexture(materialTarget_);
            if(materialDepth_.valid())dev_->destroyTexture(materialDepth_);
            if(surfaceTarget_.valid())dev_->destroyTexture(surfaceTarget_);
            if(surfaceDepth_.valid())dev_->destroyTexture(surfaceDepth_);
            if(pipeline_.valid())dev_->destroyPipeline(pipeline_);
            if(shader_.valid())dev_->destroyShader(shader_);
        }
        dev_=nullptr;vertex_={};pipeline_={};shader_={};scene_={};
        composeDepth_={};depthWidth_=depthHeight_=0;
        materialTarget_={};materialDepth_={};
        surfaceTarget_={};surfaceDepth_={};
        receiverWidth_=receiverHeight_=0;
        surfaceWidth_=surfaceHeight_=0;
        material_={};receiverDepth_={};materialWidth_=materialHeight_=0;
        surface_={};surfaceReceiverDepth_={};
        surfaceMaterialWidth_=surfaceMaterialHeight_=0;
        sceneToken_=materialToken_=surfaceToken_=0;frameCounter_=0;
        sourcesPublished_=geometryPublished_=enabled_=aoOnly_=false;
        rtPacket_.reset();
        requestedQuality_=quality_=LumaWeaveQuality::Balanced;
        adaptiveEnabled_=false;composeWithStaticGrid_=false;checkedReceiverPrevious_=false;
        checkedGeometry_.ordinaryPublished();checkedViewDemand_.reset();
        graphicsUse_.afterGpuIdle();
        frame_={};last_={};
        return true;
    }

    size_t pendingRetiredTextures() const {
        return retiredTextures_.pendingCount()+producer_.pendingRetiredTextures();
    }
    size_t unfencedRetiredTextures() const {
        return retiredTextures_.unfencedCount()+producer_.unfencedRetiredTextures();
    }
    size_t collectRetiredTextures() {
        if(!dev_)return 0;
        const size_t count=retiredTextures_.collect(lumaWeaveCompletedFence(*dev_),
            [this](gfx::TextureHandle h){dev_->destroyTexture(h);});
        return count+producer_.collectRetiredTextures();
    }
    // Host MUST prove full GPU device/queue idle before calling, outside
    // render passes and with all previous submissions finished. This is not
    // a CPU-frame-count or a compute-marker completion shortcut.
    bool drainRetiredAfterGpuIdle() {
        if(producer_.busy() || !producer_.drainRetiredAfterGpuIdle())return false;
        if(dev_)retiredTextures_.drainAfterGpuIdle(
            [this](gfx::TextureHandle h){dev_->destroyTexture(h);});
        nativeAoOwner_.shutdownAfterGpuIdle();nativeAoTemporalOwner_.shutdownAfterGpuIdle();nativeAoRigidMotionOwner_.shutdownAfterGpuIdle();softwareAoOwner_.shutdownAfterGpuIdle();aoGeometryRing_.shutdownAfterGpuIdle();aoGpuGeometryOwner_.shutdownAfterGpuIdle();aoRegionalOwner_.shutdownAfterGpuIdle();nativeAssist_.shutdownAfterGpuIdle();nativeDiagnostic_.shutdownAfterGpuIdle();nativeOpaqueOwner_.shutdownAfterGpuIdle();
        nativeAssistAdaptive_.reset(dev_);
        cancelHybridNativeAo();
        graphicsUse_.afterGpuIdle();
        return true;
    }

    bool ready() const{return dev_ && producer_.ready() && pipeline_.valid();}
    bool softwareAoOnly()const{return aoOnly_;}
    bool aoReady()const{return dev_&&(ready()||aoOnly_)&&hybrid::hybridAoCompositeBackend(*dev_);}
    // See the header: the host owns the disjointness of grid and Luma sources.
    void setStaticGridComposition(bool on){composeWithStaticGrid_=on;}
    bool staticGridComposition() const{return composeWithStaticGrid_;}
    void setEnabled(bool on){enabled_=on&&!aoOnly_;}
    bool enabled() const{return enabled_;}
    bool allowsLegacyLocalVsmDirect()const override{
        // A conflict must not transfer ownership to a different virtual
        // lighting route. Ordinary legacy fallback remains available.
        return (!enabled_||quality_==LumaWeaveQuality::Off)&&downstream_.allowsLegacyLocalVsmDirect();
    }
    bool allowsSunVsmMaterialReceivers()const override{
        // Material/normal captures run before primary colour and contain
        // no local direct contribution. Checked/temporal/AO paths still
        // require their own parity contract.
        return enabled_&&quality_!=LumaWeaveQuality::Off&&ready()&&
            !legacyConflict()&&!checkedGeometry_.requiresChecked()&&!checkedViewDemand_.required()&&
            !hybridRuntime_&&!nativeAoPending()&&downstream_.supportsLegacyLocalSurfaceLighting();
    }
    void setQuality(LumaWeaveQuality q) {
        // Called by the native coordinator EVERY frame. Never reset the
        // adaptive controller merely because the requested upper tier stays
        // the same; that would prevent hysteresis from ever converging.
        if(q==requestedQuality_) {
            if(!adaptiveEnabled_)quality_=q;
            return;
        }
        requestedQuality_=q;
        quality_=q;
        if(adaptiveEnabled_ && q!=LumaWeaveQuality::Off)adaptive_.setQuality(q);
    }
    LumaWeaveQuality quality() const{return quality_;}
    // Exact tier: shadow rays per pixel (1) or per 2x2 block with a depth-guided ratio (2).
    void setExactShadowDownsample(uint32_t factor){producer_.setExactShadowDownsample(factor);}
    uint32_t exactShadowDownsample() const{return producer_.exactShadowDownsample();}
    void setAdaptiveBudgetEnabled(bool on) {
        if(adaptiveEnabled_==on)return;
        if(on && requestedQuality_==LumaWeaveQuality::Exact)return; // Exact never trades accuracy
        adaptiveEnabled_=on;
        if(!on) {
            quality_=requestedQuality_;
        } else if(requestedQuality_!=LumaWeaveQuality::Off) {
            adaptive_.setQuality(requestedQuality_);
        }
    }
    bool adaptiveBudgetEnabled() const{return adaptiveEnabled_;}
    const LumaWeaveAdaptiveBudget& adaptiveBudget() const{return adaptive_;}
    const FrameStats& stats() const{return last_;}
    const LumaWeaveScreenMetal& screen() const{return producer_;}

    // Host must call on the owning device thread after beginFrame and before
    // any rendering pass. This allows changes after a prior GPU fence arrived.
    LumaWeaveScreenMetal::Completion pollGpu(){
        return producer_.poll();
    }
    // Only when Metal's asynchronous marker readback is unavailable AND the
    // host has confirmed the command buffer completed using a real GPU fence.
    bool confirmExternalGpuCompletion(uint64_t serial,bool success) {
        return producer_.confirmExternalCompletion(serial,success);
    }

    // Called after the renderer's local atlas raster, outside encoders.
    // Upload is opt-in via the matching geometry certificate in the caster
    // request. The ordinary opaque hybrid compute variant may consume it;
    // unsupported checked variants retain their existing ray path.
    void acceptLocalVsmShadowPacket(Renderer3D& renderer) override{
        producer_.revokeVirtualShadowPacket();
        if(!enabled_||quality_==LumaWeaveQuality::Off||!ready()||!sourcesPublished_||
           !geometryPublished_||!rtPacket_||legacyConflict())return;
        LumaVsmGpuPacket packet;
        if(renderer.buildLumaVsmGpuPacket(*rtPacket_,producer_.geometryRevision(),packet))
            producer_.stageVirtualShadowPacket(packet);
    }
    LumaVsmGpuBinding localVsmGpuBinding()const{return producer_.virtualShadowBinding();}
    void setLocalShadowDiagnostics(bool enabled){producer_.setVirtualShadowDiagnostics(enabled);}

    bool publishSources(const LumaWeaveRegistry& sources,
                        const LumaWeaveClusters& clusters) {
        if(!ready())return false;
        // Source values can be unchanged while a camera-following clustered
        // grid scrolls. That changes CSR indices/origin and MUST republish
        // the GPU packet before shading with the new camera positions.
        if(sourcesPublished_ && producer_.sourceRevision()==sources.revision() &&
           producer_.clusterGeneration()==clusters.buildGeneration())
            return true;
        auto packet=std::make_shared<LumaGpuInputPacket>(packLumaSources(sources,clusters));
        if(!producer_.setSources(*packet))return false;
        sourcesPublished_=true;
        rtPacket_=std::move(packet);   // the same lights / clusters for ray-traced reflection hits
        return true;
    }
    bool publishGeometry(const GiGpuBvh& bvh,uint64_t revision) {
        if(!ready()||!checkedGeometry_.allowsOrdinaryPublication(revision))return false;
        if(geometryPublished_ && producer_.geometryRevision()==revision)
            return true;
        if(!producer_.setGeometry(bvh,revision))return false;
        geometryPublished_=true;
        checkedGeometry_.ordinaryPublished();
        return true;
    }

    // Explicit publication of a newly built checked receiver BVH. Never
    // accept a stale revision through the ordinary publication reuse path.
    // A replacement packet is restricted to this checked view; if terrain
    // registration refuses, no direct Luma is composed until the host
    // successfully publishes a newer matching ordinary or checked BVH.
    bool canPublishFreshCheckedGeometry(uint64_t revision,uint64_t sceneToken)const {
        return sceneToken&&sceneToken_==sceneToken&&revision&&checkedViewDemand_.admits(revision)&&
               checkedReceiverBaseInputs()&&!material_.valid()&&!surface_.valid()&&
               checkedGeometry_.allowsOrdinaryPublication(revision)&&
               (!geometryPublished_||revision>producer_.geometryRevision());
    }
    bool publishFreshCheckedGeometry(const GiGpuBvh& bvh,uint64_t revision,uint64_t sceneToken,
                                     size_t maxTriangles=GiGpuBvh::kMaxTriangles) {
        if(bvh.triangles.empty()||!canPublishFreshCheckedGeometry(revision,sceneToken))return false;
        // Stage the checked-only restriction before touching GPU storage.
        // On refusal the previous restriction and geometry remain unchanged.
        auto next=checkedGeometry_;
        if(!next.checkedPublished({sceneToken,revision})||
           !producer_.setGeometry(bvh,revision,maxTriangles))return false;
        geometryPublished_=true;checkedGeometry_=next;
        return true;
    }

    // CPU-authored UV-aware geometry is likewise restricted to the exact
    // checked view. Host must supply a complete immutable caster snapshot;
    // this API never silently replaces only a subset of the scene.
    bool publishFreshCheckedAlphaGeometry(const GiCpuAlphaVisibility& snapshot,
            uint64_t revision,uint64_t sceneToken){
        if(!canPublishFreshCheckedGeometry(revision,sceneToken))return false;
        auto next=checkedGeometry_;
        if(!next.checkedPublished({sceneToken,revision})||
           !producer_.setAlphaGeometry(snapshot,revision,sceneToken))return false;
        geometryPublished_=true;checkedGeometry_=next;return true;
    }

    // Explicit Metal/Vulkan sorted ALR2. Declare checked-only demand even on
    // refusal so an older ordinary/ALPH packet cannot light this view.
    // The host still certifies the complete scene/receiver roster.
    bool publishFreshCheckedReliefGeometry(const GiCpuAlphaVisibility& snapshot,
            std::span<const LumaGpuReliefBinding> bindings,uint64_t revision,uint64_t sceneToken){
        if(!sceneToken||sceneToken_!=sceneToken||!requireCheckedSurfaceView(revision)||
           !canPublishFreshCheckedGeometry(revision,sceneToken))return false;
        auto next=checkedGeometry_;
        if(!next.checkedPublished({sceneToken,revision})||
           !producer_.setReliefGeometry(snapshot,bindings,revision,sceneToken))return false;
        geometryPublished_=true;checkedGeometry_=next;return true;
    }

    // Mixed ALR2 follows the same checked-only demand and native status
    // gate. A failed tail build/refit cannot authorize stale composition.
    bool publishFreshCheckedGpuReliefCasterGeometry(
            std::span<const GiGpuBvhTri> prefix,std::span<const GiCpuAlphaTriangle> prefixCoverage,
            std::span<const std::shared_ptr<const GiCpuAlphaImage>> images,
            std::span<const LumaGpuReliefBinding> bindings,
            std::span<const GiGpuVertexCasterRange> ranges,uint64_t revision,uint64_t sceneToken,
            size_t maxTriangles=GiGpuBvh::kMaxPagedTriangles,
            std::span<const GiGpuClusterCasterBatch> clusters={},
            std::span<const GiGpuDeformedCasterBatch> deformed={}){
        if(!sceneToken||sceneToken_!=sceneToken||!requireCheckedSurfaceView(revision)||
           !canPublishFreshCheckedGeometry(revision,sceneToken))return false;
        auto next=checkedGeometry_;
        if(!next.checkedPublished({sceneToken,revision})||
           !producer_.setGpuReliefCasterGeometry(prefix,prefixCoverage,images,bindings,ranges,
                                                  revision,sceneToken,maxTriangles,clusters,deformed))return false;
        geometryPublished_=true;checkedGeometry_=next;return true;
    }

    // Explicit ALR3: no ordinary fallback or history substitution on
    // refusal. The terrain source and complete caster roster were frozen
    // in the actual masked submission barrier, not a previous frame.
    bool publishFreshCheckedTerrainReliefGeometry(const LumaGpuTerrainReliefNativePacket& terrain,
            uint64_t revision,uint64_t sceneToken,size_t maxTriangles=GiGpuBvh::kMaxPagedTriangles,
            std::span<const GiGpuVertexCasterRange> ranges={},
            std::span<const GiGpuClusterCasterBatch> clusters={},
            std::span<const GiGpuDeformedCasterBatch> deformed={}){
        if(!sceneToken||sceneToken_!=sceneToken||!requireCheckedSurfaceView(revision)||
           !canPublishFreshCheckedGeometry(revision,sceneToken))return false;
        auto next=checkedGeometry_;
        if(!next.checkedPublished({sceneToken,revision})||
           !producer_.setTerrainReliefGeometry(terrain,revision,sceneToken,maxTriangles,ranges,clusters,deformed))return false;
        geometryPublished_=true;checkedGeometry_=next;return true;
    }

    // Only the explicit checked receiver route may publish GPU-authored
    // geometry. The producer owns the inactive destination and encoders.
    bool publishFreshCheckedGpuCasterGeometry(std::span<const GiGpuBvhTri> prefix,
            std::span<const GiGpuVertexCasterRange> ranges,uint64_t revision,uint64_t sceneToken,
            size_t maxTriangles=GiGpuBvh::kMaxPagedTriangles,
            std::span<const GiGpuClusterCasterBatch> clusters={},
            std::span<const GiGpuDeformedCasterBatch> deformed={},const LumaGpuAlphaFixedTail* alpha=nullptr) {
        if(!canPublishFreshCheckedGeometry(revision,sceneToken))return false;
        auto next=checkedGeometry_;
        if(!next.checkedPublished({sceneToken,revision})||
           !producer_.setGpuCasterGeometry(prefix,ranges,revision,sceneToken,maxTriangles,clusters,deformed,alpha))return false;
        geometryPublished_=true;checkedGeometry_=next;return true;
    }

    // The caller must publish this material texture for EXACTLY this scene
    // token; the texture must be filled during the same view's renderer pass.
    // In particular an old material G-buffer from another viewport is unsafe.
    uint64_t currentViewToken()const{return sceneToken_;}
    void beginView(uint64_t sceneToken) {
        if(!sceneToken)throw std::invalid_argument("LumaWeave requires nonzero view serial");
        if(sceneToken_&&sceneToken_!=sceneToken&&nativeAoPending())cancelHybridNativeAo();
        checkedGeometry_.leaveView();checkedViewDemand_.reset();
        sceneToken_=sceneToken;
        nativeDiagnosticFrame_={};nativeAssistFrame_={};nativeOpaqueCandidate_={};
        if(dev_){
            nativeDiagnostic_.collect(dev_->gpuCompletedFence());
            nativeAssist_.collect(dev_->gpuCompletedFence());
        }
        material_={};receiverDepth_={};
        surface_={};surfaceReceiverDepth_={};
        materialToken_=surfaceToken_=0;
    }
    // An explicit checked host calls this before attempting any capture.
    // Even if no new BVH is published, this view cannot composite a prior
    // ordinary packet or reuse a confirmed direct-light history.
    bool requireCheckedSurfaceView(uint64_t revision) noexcept {
        const bool valid=checkedViewDemand_.require(revision);
        return sceneToken_!=0&&valid;
    }
    bool checkedSurfaceViewRequired()const noexcept{return checkedViewDemand_.required();}
    // Current borrowed receiver attachments, valid during this token only.
    // Diagnostic consumers must queue readback after the writer passes close.
    struct ReceiverAttachments {
        gfx::TextureHandle material, materialDepth, surface, surfaceDepth;
    };
    ReceiverAttachments receiverAttachments(uint64_t token) const noexcept {
        if (!token || token != sceneToken_ || token != materialToken_ || token != surfaceToken_)
            return {};
        return {material_, receiverDepth_, surface_, surfaceReceiverDepth_};
    }
    bool setReceiverMaterial(gfx::TextureHandle albedoMetallic,
                             gfx::TextureHandle receiverDepth,uint32_t width,
                             uint32_t height,uint64_t sceneToken) {
        if(!ready() || !albedoMetallic.valid() || !receiverDepth.valid() || !sceneToken ||
           sceneToken!=sceneToken_ || !width||!height ||
           width>16384||height>16384)
            return false;
        material_=albedoMetallic;
        receiverDepth_=receiverDepth;
        materialWidth_=width;materialHeight_=height;
        materialToken_=sceneToken;
        return true;
    }

    // Optional full-resolution world normal.xyz / roughness.w from a custom
    // opaque renderer. Only accepted for the same explicitly begun scene
    // token as the original material buffer and an independent depth buffer.
    bool setReceiverSurface(gfx::TextureHandle normalRoughness,
                            gfx::TextureHandle surfaceDepth,uint32_t width,
                            uint32_t height,uint64_t sceneToken) {
        if(!ready()||!normalRoughness.valid()||!surfaceDepth.valid()||
           !sceneToken||sceneToken!=sceneToken_||!width||!height||
           width>16384||height>16384)return false;
        surface_=normalRoughness;
        surfaceReceiverDepth_=surfaceDepth;
        surfaceMaterialWidth_=width;
        surfaceMaterialHeight_=height;
        surfaceToken_=sceneToken;
        return true;
    }

    bool active() const override {return downstream_.active();}
    // Object motion: the downstream PRISMA owns velocity and its history; Luma
    // forwards every hook (motion blur / TAA keep object velocity behind Luma)
    // and borrows the current frame's velocity for its own temporal history.
    bool wantsObjectMotionVectors() const override {return downstream_.wantsObjectMotionVectors();}
    bool acceptStaticSurfaceHistory(std::span<const StaticSurfaceHistoryKey> keys,bool complete)override {
        // No admission of Luma's independent temporal receiver history.
        // The downstream canonical owner still needs the departure event.
        return downstream_.acceptStaticSurfaceHistory({},complete&&keys.empty());
    }
    gfx::TextureHandle objectMotionSceneDepth() const override {return downstream_.objectMotionSceneDepth();}
    uint64_t objectMotionEpoch(uint64_t viewId) const override {return downstream_.objectMotionEpoch(viewId);}
    bool objectMotionContext(uint64_t& viewId,mat4& previousViewProj) const override {
        return downstream_.objectMotionContext(viewId,previousViewProj);
    }
    void acceptObjectMotionVectors(gfx::TextureHandle texture) override {
        acceptObjectMotionVectors(MotionTextureInput::legacy(texture));
    }
    void acceptObjectMotionVectors(MotionTextureInput input) override {
        objectVelocity_=input.texture;
        downstream_.acceptObjectMotionVectors(input);
    }
    void acceptMotionReactiveMask(gfx::TextureHandle texture) override {
        downstream_.acceptMotionReactiveMask(texture);
    }
    // Shared surface G-buffer (SurfaceGBuffer.h) belongs to the downstream PRISMA consumers.
    // Borrowed per-view runtime and pipelines; host owns allocation and fences.
    void configureHybridView(hybrid::HybridViewRuntime& runtime,const hybrid::HybridPipelines& pipelines,
                             hybrid::FusedUniforms uniforms,uint32_t budget,uint32_t modes) {
        hybridRuntime_=&runtime;hybridPipelines_=&pipelines;hybridUniforms_=uniforms;
        hybridBudget_=budget;hybridModes_=modes&7u;hybridEncoded_=false;
    }
    // Host supplies a separate full-resolution RGBA16F storage/copy target.
    void configureHybridComposite(const hybrid::HybridCoordinator& coordinator,
                                  hybrid::CompositeInputs inputs,gfx::TextureHandle output) {
        hybridCoordinator_=&coordinator;hybridCompositeInputs_=inputs;hybridCompositeOutput_=output;
    }
    bool hybridEncoded() const {return hybridEncoded_;}
    uint32_t hybridCompositedModes() const {return hybridCompositedModes_;}
    bool wantsSurfaceGBuffer() const override {return hybridRuntime_ || nativeAoPending() || downstream_.wantsSurfaceGBuffer();}
    void acceptSurfaceGBuffer(gfx::TextureHandle texture,int w,int h) override {
        hybridSurface_=texture;hybridSurfaceW_=w;hybridSurfaceH_=h;
        downstream_.acceptSurfaceGBuffer(texture,w,h);
    }
    // RT reflections (RtReflections.h) are composited by the downstream PRISMA.
    bool wantsRayTracedReflections() const override {return downstream_.wantsRayTracedReflections();}
    bool wantsRayTracingScene() const override {
        const bool aoNeedsNative=!aoOnly_&&
            ((deferredAo_.token&&!deferredAo_.settings.softwareOnly)||
             (nativeAoPbr_.valid()&&!nativeAoPbr_.softwareOnly)||
             bool(nativeAoConsumer_)||nativeAoComposite_.exactLobe);
        return hybridNativeRequested_||(aoNeedsNative&&dev_&&dev_->info().rayTracingHardware)||
            downstream_.wantsRayTracingScene();
    }
    // Explicit opt-in; renderer builds the existing RT scene through its
    // scene request path. AO/batch-only requests must not suppress forward SSR.
    void requestHybridNativeScene(bool enabled) {hybridNativeRequested_=enabled;}
    const RtFrameResources& hybridNativeScene() const {return hybridNativeScene_;}
    // One-shot externally prepared ray batch, consumed in resolve before PRISMA.
    void configureHybridNativeBatch(hybrid::HybridTraceFrameBuffers buffers,
        gfx::ComputeHandle query,gfx::ComputeHandle pack,gfx::ComputeHandle fuse,
        hybrid::HybridNativePackParams params,uint64_t budget) {
        nativeBatch_=buffers;nativeQuery_=query;nativePack_=pack;nativeFuse_=fuse;
        nativeParams_=params;nativeBudget_=budget;nativeBatchPending_=true;
    }
    bool hybridNativeBatchEncoded() const {return nativeBatchEncoded_;}
    // One-shot before Renderer3D::render. Consumer encodes synchronously in
    // resolve; it must not retain the buffer or multiply the entire HDR scene.
    using NativeAoConsumer=std::function<bool(gfx::Device&,hybrid::HybridLightingBuffer,uint32_t,uint32_t)>;
    bool configureHybridNativeAo(const hybrid::HybridAoViewRequest& request,NativeAoConsumer consumer) {
        if(!ready()||nativeAoPending()||!request.valid()||!consumer||!dev_->info().rayTracing||
           !dev_->supportsCompute()||!dev_->gpuHealthy())return false;
        nativeAoRequest_=request;nativeAoConsumer_=std::move(consumer);nativeAoStats_={};
        return true;
    }
    hybrid::HybridAoFrameResult hybridNativeAoStats() const {return nativeAoStats_;}
    uint64_t hybridNativeAoBytes() const {return nativeAoOwner_.bytes()+nativeAoTemporalOwner_.bytes()+nativeAoRigidMotionOwner_.bytes()+softwareAoOwner_.bytes()+nativeDiagnostic_.bytes()+nativeAssist_.bytes();}
    hybrid::HybridTraceBackend hybridAoBackend()const{return aoBackend_;}
    hybrid::HybridAoTemporalResult hybridNativeAoTemporalStats() const {return nativeAoTemporalStats_;}
    hybrid::HybridAoNativeDiagnosticReport hybridAoNativeValidationReport()const{
        auto r=nativeDiagnosticFrame_;r.completed=nativeDiagnostic_.latest(r.sourceId);return r;
    }
    hybrid::HybridAoNativeAssistReport hybridAoNativeAssistReport()const{
        auto r=nativeAssistFrame_;r.completed=nativeAssist_.latest(r.sourceId,r.revision);
        if(r.comparable)r.timing=nativeAssistAdaptive_.report(r.sourceId,r.revision);
        return r;
    }
    void invalidateHybridNativeAoHistory(uint64_t world,uint64_t camera){nativeAoTemporalOwner_.invalidate(world,camera);}
    // Host supplies a current-view decomposition texture and independent
    // RGBA16F storage/copy output. No certificate means no HDR modification.
    bool configureHybridNativeAoComposite(const hybrid::HybridAoViewRequest& request,
                                           const hybrid::HybridAoCompositeInput& input) {
        if(!ready()||nativeAoPending()||!request.valid()||!input.valid()||input.receiverRegion.enabled||
           input.sceneToken!=sceneToken_||request.width>input.width||request.height>input.height||
           !dev_->info().rayTracing||!dev_->supportsCompute()||!dev_->gpuHealthy())return false;
        nativeAoRequest_=request;nativeAoComposite_=input;nativeAoStats_={};
        return true;
    }
    // Native capture: no externally prepared lobe/output required.
    // Explicit certificate and budgets remain mandatory.
    bool configureHybridNativeAoPbr(const hybrid::HybridAoViewRequest& request,
                                    const hybrid::HybridAoPbrSettings& settings) {
        if(!aoReady()||nativeAoPending()||!settings.valid()||request.clearDepth!=1.f||
           (dev_->info().backend==gfx::Backend::GLES3&&settings.rigidMotion.enabled)||
           !dev_->supportsCompute()||!dev_->gpuHealthy())return false;
        if(settings.reactiveHistory.enabled()&&settings.reactiveHistory.halo<
           hybrid::hybridAoRegionMinHalo(request.radius,request.bias,request.epsilon,
               std::max(request.distanceError,settings.software.distanceError),settings.software.boundsPadding)+settings.temporal.worldTolerance)return false;
        if(settings.receiverRegion.enabled&&settings.receiverRegion.halo<
           hybrid::hybridAoRegionMinHalo(request.radius,request.bias,request.epsilon,
                                        settings.software.distanceError,settings.software.boundsPadding))return false;
        const bool native=!aoOnly_&&!settings.softwareOnly&&!settings.software.transmission()&&dev_->info().rayTracingHardware&&dev_->info().rayTracing&&request.valid();
        const bool software=hybrid::hybridAoTraceBackend(*dev_,settings.software.instanced(),settings.software.cutout())&&
            settings.software.matchesView(sceneToken_,dev_->gpuSubmissionFence())&&request.validForSoftware(settings.software.maxVisits,settings.software.instanced(),settings.software.cutout(),settings.software.transmission());
        if(!native&&!software)return false;
        nativeAoRequest_=request;nativeAoPbr_=settings;
        if(settings.software.transmission()||aoOnly_||dev_->info().backend==gfx::Backend::GLES3)nativeAoPbr_.softwareOnly=true;
        nativeAoStats_={};aoBackend_=hybrid::HybridTraceBackend::Disabled;return true;
    }
    // Share a producer-owned BVH, pinning its exact published content through
    // this submission. Hardware remains preferred unless softwareOnly is set.
    bool configureHybridSharedAoPbr(const hybrid::HybridAoViewRequest& request,
                                    hybrid::HybridAoPbrSettings settings,
                                    hybrid::SdfBvhUpload& upload,
                                    const hybrid::HybridAoSoftwareCertificate& certificate) {
        if(!aoReady()||nativeAoPending()||!sceneToken_||
           !request.validForSoftware(certificate.maxVisits))return false;
        auto scene=hybrid::borrowHybridAoSoftwareScene(*dev_,upload,certificate,sceneToken_);
        if(!scene)return false;
        settings.software=*scene;
        return configureHybridNativeAoPbr(request,settings);
    }
    // Deferred per-view request. Renderer supplies a certified current packet
    // after syncPersistentModels, before RT selection or any AO MRT admission.
    // Separate geometry budget covers all ring generations, not AO scratch.
    bool configureHybridRendererAoPbr(const hybrid::HybridAoViewRequest& request,
                                      const hybrid::HybridAoPbrSettings& settings,
                                      uint64_t geometryBudget) {
        if(!aoReady()||nativeAoPending()||!sceneToken_||!settings.baseValid()||
           (dev_->info().backend==gfx::Backend::GLES3&&settings.rigidMotion.enabled)||
           settings.software.valid()||!request.baseValid()||!request.completeCoverage||
           request.clearDepth!=1.f||!geometryBudget||!dev_->supportsCompute()||!dev_->gpuHealthy())return false;
        deferredAo_={request,settings,sceneToken_,geometryBudget};
        if(aoOnly_||dev_->info().backend==gfx::Backend::GLES3)deferredAo_.settings.softwareOnly=true;
        publicationStatus_=hybrid::HybridAoPublicationStatus::Idle;
        nativeAoStats_={};aoBackend_=hybrid::HybridTraceBackend::Disabled;
        return true;
    }
    bool configureHybridRendererGpuAoPbr(const hybrid::HybridAoViewRequest& request,
                                         const hybrid::HybridAoPbrSettings& settings,
                                         uint64_t geometryBudget,uint64_t buildWorkBudget) {
        if(!buildWorkBudget||!configureHybridRendererAoPbr(request,settings,geometryBudget))return false;
        deferredAo_.buildWork=buildWorkBudget;return true;
    }
    void prepareOpaqueAoGeometry(Renderer3D& renderer) override {
        if(!deferredAo_.token)return;
        auto pending=deferredAo_;deferredAo_={};
        auto settings=pending.settings;
        nativeOpaqueCandidate_={};nativeDiagnosticFrame_={};nativeAssistFrame_={};
        nativeDiagnosticFrame_.requested=settings.nativeValidationRequested();
        nativeAssistFrame_.requested=settings.nativeAssistRequested();
        nativeAssistFrame_.adaptive=settings.nativeAssistAdaptive;
        if(!nativeAssistFrame_.requested)nativeAssistAdaptive_.reset(dev_);
        if(!settings.nativeExperimentRequested())nativeOpaqueOwner_.trimCompleted(0);
        if(!nativeDiagnosticFrame_.requested)nativeDiagnostic_.trimCompleted();
        if(!nativeAssistFrame_.requested)nativeAssist_.trimCompleted();
        settings.software={};
        publicationStatus_=hybrid::HybridAoPublicationStatus::InvalidSnapshot;
        if(aoReady()&&sceneToken_==pending.token){
            try{
                const uint64_t completed=dev_->gpuCompletedFence();
                if(pending.buildWork){
                    hybrid::HybridAoGpuGeometrySnapshot snapshot{};
                    const bool snapshotReady=renderer.queryOpaqueAoGpuGeometry(sceneToken_,snapshot)&&
                        snapshot.receiverRegion==settings.receiverRegion;
                    if(settings.automaticStaticTemporal){
                        // Only the actual current-view source proof may
                        // replace the provisional revision. Otherwise keep
                        // the original raw AO request, invalidate history.
                        settings.automaticStaticTemporal=false;
                        const bool reactive=settings.automaticReactiveTemporal;
                        const bool deformed=settings.automaticDeformedTemporal;
                        settings.automaticReactiveTemporal=false;settings.automaticDeformedTemporal=false;
                        if(reactive&&snapshotReady&&snapshot.sourceId==settings.temporal.world&&
                           snapshot.reactiveHistory.gpuBounds==deformed&&
                           snapshot.reactiveHistory.matches(settings.temporal.world,
                               snapshot.reactiveHistory.revision,settings.temporal.sequence)&&
                           !snapshot.certificate.alphaCutoutCertified&&!snapshot.instances.empty()&&
                           snapshot.reactiveHistory.halo>=hybrid::hybridAoRegionMinHalo(
                             pending.request.radius,pending.request.bias,pending.request.epsilon,
                             std::max(pending.request.distanceError,snapshot.certificate.distanceError),
                             snapshot.certificate.boundsPadding)+settings.temporal.worldTolerance){
                            settings.reactiveHistory=snapshot.reactiveHistory;
                            settings.temporal.staticGeometryCertified=false;
                            settings.temporal.reactiveGeometryCertified=true;
                            settings.temporal.sceneRevision=snapshot.reactiveHistory.revision;
                        }else if(snapshotReady&&snapshot.sourceId==settings.temporal.world&&
                           snapshot.staticSceneRevision&&
                           snapshot.staticSceneRevision==snapshot.certificate.geometryRevision&&
                           !snapshot.certificate.alphaCutoutCertified&&!snapshot.instances.empty()){
                            settings.temporal.sceneRevision=snapshot.staticSceneRevision;
                        }else{
                            nativeAoTemporalOwner_.invalidate(settings.temporal.world,settings.temporal.camera);
                            settings.temporal={};
                        }
                    }
                    // Fractional evidence has no equivalent native AO path.
                    // Do not silently downgrade an admitted transmission request.
                    if(snapshotReady&&snapshot.certificate.transmissionCertified)settings.softwareOnly=true;
                    if(snapshotReady&&pending.request.validForSoftware(snapshot.certificate.maxVisits,
                       !snapshot.instances.empty(),bool(snapshot.alphaAtlas),snapshot.certificate.transmissionCertified)){
                        aoGeometryRing_.trimCompleted(0,completed);
                        const bool regional=!snapshot.chunks.empty()||!snapshot.instances.empty()||snapshot.arenaTriangles||snapshot.arenaNodes||snapshot.arenaInstances;
                        if(regional)aoGpuGeometryOwner_.trimCompleted(0,completed);
                        else aoRegionalOwner_.trimCompleted(0,completed);
                        const uint64_t other=aoGeometryRing_.bytes()+
                            (regional?aoGpuGeometryOwner_.bytes():aoRegionalOwner_.bytes());
                        if(other>=pending.budget)
                            publicationStatus_=hybrid::HybridAoPublicationStatus::BudgetExceeded;
                        else if(regional){
                            auto scene=aoRegionalOwner_.publish(*dev_,snapshot,sceneToken_,
                                pending.budget-other,pending.buildWork);
                            publicationStatus_=aoRegionalOwner_.status();
                            if(scene)settings.software=*scene;
                            // Optional hardware diagnostics use this SAME sealed snapshot.
                            // Keep failures isolated from the admitted software publication.
                            if(scene&&settings.nativeExperimentRequested()){
                                const uint64_t rayCount=uint64_t(pending.request.width)*pending.request.height*pending.request.samples;
                                bool fits=false;
                                if(nativeDiagnosticFrame_.requested){
                                    nativeDiagnosticFrame_.sourceId=snapshot.sourceId;
                                    const auto layout=hybrid::hybridAoNativeDiagnosticLayout(rayCount);
                                    const auto otherBytes=nativeAssist_.bytes();
                                    fits=layout.valid()&&otherBytes<=settings.nativeValidationScratchBytes&&
                                         layout.bytes<=settings.nativeValidationScratchBytes-otherBytes&&layout.work<=settings.nativeValidationWork;
                                }else if(nativeAssistFrame_.requested){
                                    nativeAssistFrame_.sourceId=snapshot.sourceId;
                                    nativeAssistFrame_.revision=snapshot.certificate.geometryRevision;
                                    const auto layout=hybrid::hybridAoNativeAssistLayout(rayCount,scene->maxVisits);
                                    const auto otherBytes=nativeDiagnostic_.bytes();
                                    fits=layout.valid()&&otherBytes<=settings.nativeValidationScratchBytes&&
                                         layout.bytes<=settings.nativeValidationScratchBytes-otherBytes&&layout.work<=settings.nativeValidationWork;
                                    // A/B timings compare the same exact static source and
                                    // projection/receiver workload. No dynamic-scene promotion.
                                    const auto key=hybrid::makeHybridAoNativeAssistTimingKey(snapshot,*scene,pending.request,
                                        renderer.viewProj().m,renderer.sceneWidth(),renderer.sceneHeight());
                                    nativeAssistFrame_.comparable=snapshot.nativeOpaqueCandidate&&fits&&
                                        nativeAssistAdaptive_.prepare(*dev_,key,sceneToken_);
                                    if(!nativeAssistFrame_.comparable)nativeAssistAdaptive_.reset(dev_);
                                    nativeAssistFrame_.selected=!nativeAssistFrame_.adaptive||
                                        (nativeAssistFrame_.comparable&&nativeAssistAdaptive_.choose(sceneToken_));
                                    fits=fits&&nativeAssistFrame_.selected;
                                }
                                if(snapshot.nativeOpaqueCandidate&&fits){
                                    try{
                                        auto candidate=nativeOpaqueOwner_.publish(*dev_,snapshot,sceneToken_,
                                            settings.nativeValidationGeometryBytes,settings.nativeValidationBuildWork);
                                        if(candidate){
                                            nativeOpaqueCandidate_=*candidate;
                                            nativeDiagnosticFrame_.sceneReady=nativeDiagnosticFrame_.requested;
                                            nativeAssistFrame_.sceneReady=nativeAssistFrame_.requested;
                                            nativeAssistFrame_.warmGeometry=nativeAssistFrame_.sceneReady&&nativeOpaqueOwner_.stats().reused;
                                        }
                                    }catch(...){}
                                }
                            }
                        }else{
                            auto scene=aoGpuGeometryOwner_.publish(*dev_,snapshot,sceneToken_,
                                pending.budget-other,pending.buildWork);
                            publicationStatus_=aoGpuGeometryOwner_.status();
                            if(scene)settings.software=*scene;
                        }
                    }
                }else if(!settings.receiverRegion.enabled&&!renderer.hasOpaqueAoGpuGeometryProvider()){
                    hybrid::HybridAoGeometrySnapshot snapshot{};
                    if(renderer.queryOpaqueAoGeometry(sceneToken_,snapshot)&&
                       pending.request.validForSoftware(snapshot.certificate.maxVisits)){
                        aoGpuGeometryOwner_.trimCompleted(0,completed);
                        aoRegionalOwner_.trimCompleted(0,completed);
                        const uint64_t other=aoGpuGeometryOwner_.bytes()+aoRegionalOwner_.bytes();
                        if(other>=pending.budget)
                            publicationStatus_=hybrid::HybridAoPublicationStatus::BudgetExceeded;
                        else{
                            auto scene=aoGeometryRing_.publish(*dev_,snapshot,sceneToken_,
                                pending.budget-other);
                            publicationStatus_=aoGeometryRing_.status();
                            if(scene)settings.software=*scene;
                        }
                    }
                }
            }catch(...){publicationStatus_=hybrid::HybridAoPublicationStatus::InvalidSnapshot;}
            // The automatic proof is only available on the GPU capture
            // path. Exceptions or an alternative producer must not admit
            // provisional history. Raw AO remains eligible if published.
            if(settings.automaticStaticTemporal){
                nativeAoTemporalOwner_.invalidate(settings.temporal.world,settings.temporal.camera);
                settings.automaticStaticTemporal=false;settings.automaticReactiveTemporal=false;
                 settings.automaticDeformedTemporal=false;settings.temporal={};
            }
            // If software is unavailable, the ordinary hardware path may
            // still be admitted, but never a stale software snapshot.
            // A pose proof is optional, unlike the actual AO geometry. If
            // the regional publisher could not map every exact TLAS leaf,
            // disable history rather than reject an otherwise valid raw view.
            if(settings.reactiveHistory.gpuBounds&&
               !settings.software.reactiveNodes.matches(settings.reactiveHistory,
                   dev_->gpuSubmissionFence(),settings.software.nodeCount)){
                nativeAoTemporalOwner_.invalidate(settings.temporal.world,settings.temporal.camera);
                settings.temporal={};settings.reactiveHistory={};
            }
            if(configureHybridNativeAoPbr(pending.request,settings))return;
        }
        if(settings.temporal.enabled)
            nativeAoTemporalOwner_.invalidate(settings.temporal.world,settings.temporal.camera);
    }
    hybrid::HybridAoPublicationStatus hybridAoPublicationStatus()const{return publicationStatus_;}
    uint64_t hybridAoGeometryBytes()const{return aoGeometryRing_.bytes()+aoGpuGeometryOwner_.bytes()+aoRegionalOwner_.bytes()+nativeOpaqueOwner_.bytes();}
    uint64_t hybridAoNativeDiagnosticBytes()const{return nativeDiagnostic_.bytes()+nativeAssist_.bytes();}
    hybrid::HybridAoGpuBuildStats hybridAoGpuBuildStats()const{return aoGpuGeometryOwner_.stats();}
    hybrid::HybridAoRegionalStats hybridAoRegionalStats()const{return aoRegionalOwner_.stats();}
    uint64_t opaqueIndirectDiffuseTargetBudget() const override {
        // Charge the four reconstruction taps before allocating MRT textures.
        if(!nativeAoPbr_.valid()||!aoReady()||!downstream_.linearScene())return 0;
        return std::min(nativeAoPbr_.targetBudget/16,nativeAoPbr_.workBudget/4)*16;
    }
    hybrid::HybridAoReflectionReplayRequest opaqueAoReflectionReplayRequest() const override {
        const auto& s=nativeAoPbr_;
        if(!s.valid()||!aoReady()||!s.allowReflectionReplay||!dev_->supportsExactDepthReplay()||!downstream_.linearScene())return {};
        return {std::min(s.targetBudget/24,s.workBudget/4)*24,s.replayTriangleBudget,s.maxReplayDraws,s.maxReplayInstances};
    }
    void acceptOpaqueAoReplayReference(gfx::TextureHandle surface) override {nativeAoReplayReference_=surface;}
    hybrid::HybridAoMotionRasterRequest opaqueAoMotionRasterRequest(int w,int h) const override {
        const auto& s=nativeAoPbr_;const auto& t=s.temporal;const auto& r=s.rigidMotion;
        if(!s.valid()||!r.enabled||!t.motionGeometryCertified||w<=0||h<=0||
           nativeAoRequest_.width>uint32_t(w)||nativeAoRequest_.height>uint32_t(h)||
           uint64_t(w)*uint64_t(h)>r.targetBudget/r.targetStride()||
           uint64_t(nativeAoRequest_.width)*nativeAoRequest_.height>r.workBudget)return {};
        return {t.world,t.camera,t.epoch,t.sceneRevision,t.sequence,r.maxRows,r.targetBudget,r.includeDeformed,r.maxDeformedRows};
    }
    void acceptOpaqueAoMotionRaster(gfx::TextureHandle identity,std::span<const hybrid::HybridAoRigidMotionRow> rows) override {
        nativeAoMotionIdentity_=identity;nativeAoMotionRows_=rows;
    }
    void resolveOpaqueIndirectDiffuse(gfx::Device& d,gfx::TextureHandle color,gfx::TextureHandle depth,
        gfx::TextureHandle surface,gfx::TextureHandle lobe,gfx::TextureHandle output,
        const mat4& vp,int w,int h) override {
        if(!nativeAoPbr_.valid())return;
        const auto settings=nativeAoPbr_;nativeAoPbr_={};
        const auto request=nativeAoRequest_;nativeAoRequest_={};
        nativeAoStats_={};
        if(&d!=dev_||!downstream_.linearScene()||w<=0||h<=0||w!=viewWidth_||h!=viewHeight_||
           request.width>uint32_t(w)||request.height>uint32_t(h)||
           !sceneToken_||uint64_t(w)*uint64_t(h)>settings.targetBudget/16)return;
        auto input=settings.input(lobe,output,sceneToken_,uint32_t(w),uint32_t(h));
        input.referenceSurface=nativeAoReplayReference_;
        if(!input.valid())return;
        const auto receiver=makeNativeAoReceiver(d,vp,request,uint32_t(w),uint32_t(h),settings.receiverRegion);
        nativeAoTemporalStats_={};
        hybrid::HybridBackendRequest backendRequest{};backendRequest.allowNative=!settings.softwareOnly&&request.valid();backendRequest.allowScreen=false;
        hybrid::HybridBackendResources resources{};
        resources.nativeSceneReady=hybridNativeScene_.available&&hybridNativeScene_.textureCapacity&&d.textureTableCaps().supported;
        resources.nativeKernelReady=true; // owner creates/validates actual kernels before encoding
        resources.softwareReady=settings.software.matchesView(sceneToken_,d.gpuSubmissionFence())&&request.validForSoftware(settings.software.maxVisits,settings.software.instanced(),settings.software.cutout(),settings.software.transmission());
        resources.softwareGlesReady=d.info().backend==gfx::Backend::GLES3&&hybrid::hybridAoCompositeBackend(d)&&
            hybrid::hybridAoTraceBackend(d,settings.software.instanced(),settings.software.cutout());
        aoBackend_=hybrid::selectHybridBackend(d,backendRequest,resources);
        const bool software=aoBackend_==hybrid::HybridTraceBackend::SoftwareCompute;
        // Reactive transport revision is independent of the rebuilt TLAS.
        // Backend/source ABI and all current-view geometry checks remain
        // mandatory; only explicitly proven unaffected history survives.
        const uint64_t revision=software?(settings.reactiveHistory.enabled()?settings.reactiveHistory.revision:settings.software.revision):hybridNativeScene_.tableRevision;
        const uint32_t frame=++nativeAoFrame_;
        auto consumer=[&](gfx::Device& device,hybrid::HybridLightingBuffer ao,
                                  hybrid::HybridLightingBuffer receivers,uint32_t lw,uint32_t lh){
                if(settings.temporal.enabled){
                    auto motion=settings.motion;
                    if(settings.rigidMotion.enabled)motion=nativeAoRigidMotionOwner_.run(device,nativeAoMotionIdentity_,nativeAoMotionRows_,receivers,receiver,settings.temporal,settings.rigidMotion);
                    hybrid::HybridAoPoseHistoryInput pose{};
                    if(software&&settings.reactiveHistory.gpuBounds){
                        pose.nodes=settings.software.nodes;pose.nodeCount=settings.software.nodeCount;
                        std::copy_n(settings.software.origin,3,pose.origin.begin());
                        pose.packet=settings.software.reactiveNodes;
                    }
                    nativeAoTemporalStats_=nativeAoTemporalOwner_.run(device,ao,receivers,request,settings.temporal,
                        receiver,vp.m,revision,[&](hybrid::HybridLightingBuffer filtered){
                            return composeNativeAo(device,filtered,receiver,input,lw,lh,color,depth,surface,true);
                        },motion,software?settings.software.historySource:0u,settings.reactiveHistory,pose);
                    if(nativeAoTemporalStats_.consumed)return true;
                    // If the consumer was attempted and failed, do not apply
                    // a second HDR correction to a potentially modified scene.
                    if(nativeAoTemporalStats_.encoded)return false;
                }
                return composeNativeAo(device,ao,receiver,input,lw,lh,color,depth,surface);
            };
        // One backend per view; never retry after a consumer may have changed HDR.
        hybrid::HybridAoTraceMeasurement traceMeasurement{};
        const bool sameTimingView=nativeAssistFrame_.comparable&&
            nativeAssistAdaptive_.matchesView(vp.m,w,h);
        if(nativeAssistFrame_.comparable&&!sameTimingView)nativeAssistFrame_.comparable=false;
        const bool measureTrace=software&&settings.nativeAssistRequested()&&sameTimingView&&
            nativeAssistAdaptive_.canMeasure()&&(!nativeAssistFrame_.sceneReady||nativeAssistFrame_.warmGeometry);
        if(software)nativeAoStats_=softwareAoOwner_.run(d,settings.software,sceneToken_,depth,surface,receiver,request,frame,consumer,
          [&](gfx::Device& device,hybrid::HybridLightingBuffer rays,hybrid::HybridLightingBuffer evidence,uint32_t count){
            if(!nativeDiagnosticFrame_.sceneReady||!settings.nativeValidationRequested())return;
            const auto otherBytes=nativeAssist_.bytes();
            if(otherBytes>=settings.nativeValidationScratchBytes)return;
            nativeDiagnosticFrame_.submitted=nativeDiagnostic_.submit(device,nativeOpaqueCandidate_,settings.software,
                sceneToken_,rays,evidence,count,std::max(request.distanceError,settings.software.distanceError),
                request.tolerance,settings.nativeValidationScratchBytes-otherBytes,settings.nativeValidationWork);
            if(nativeDiagnosticFrame_.submitted){
                nativeDiagnosticFrame_.submittedView=sceneToken_;nativeDiagnosticFrame_.submittedFence=device.gpuSubmissionFence();
                nativeDiagnosticFrame_.submittedRays=count;
            }
          },
          [&](gfx::Device& device,hybrid::HybridLightingBuffer rays,hybrid::HybridLightingBuffer evidence,uint32_t count){
            if(!nativeAssistFrame_.sceneReady||!settings.nativeAssistRequested())return false;
            // A cold AS build is a warmup, never a comparable trace probe.
            // If timing was refused (e.g. nested editor scope), use software.
            if(nativeAssistFrame_.adaptive&&(!sameTimingView||!nativeAssistFrame_.warmGeometry||!traceMeasurement.tag))return false;
            const auto otherBytes=nativeDiagnostic_.bytes();
            if(otherBytes>=settings.nativeValidationScratchBytes)return false;
            nativeAssistFrame_.attempted=true;
            nativeAssistFrame_.encoded=nativeAssist_.run(device,nativeOpaqueCandidate_,settings.software,sceneToken_,
                rays,evidence,count,std::max(request.distanceError,settings.software.distanceError),
                request.tolerance,settings.nativeValidationScratchBytes-otherBytes,settings.nativeValidationWork,
                &nativeAssistFrame_.countsSubmitted);
            if(nativeAssistFrame_.encoded){
                nativeAssistFrame_.view=sceneToken_;nativeAssistFrame_.fence=device.gpuSubmissionFence();
                nativeAssistFrame_.rays=count;
            }
            return nativeAssistFrame_.encoded;
          },measureTrace?&traceMeasurement:nullptr);
        else if(aoBackend_==hybrid::HybridTraceBackend::NativeRayQuery)
            nativeAoStats_=nativeAoOwner_.run(d,hybridNativeScene_,depth,surface,receiver,request,frame,consumer);
        // Never learn a software baseline from a failed assisted attempt.
        // Partial trace/HDR failure is cancelled by the software owner.
        if(traceMeasurement.tag){
            if(nativeAoStats_.consumed&&nativeAoStats_.fenced&&sameTimingView&&
               (!nativeAssistFrame_.attempted||nativeAssistFrame_.encoded))
                nativeAssistAdaptive_.record(d,traceMeasurement.tag,traceMeasurement.fence,sceneToken_,nativeAssistFrame_.encoded);
            else d.gpuScopeTimingRouter().cancel(traceMeasurement.tag);
        }
        if(settings.temporal.enabled&&!nativeAoStats_.consumed)
            nativeAoTemporalOwner_.invalidate(settings.temporal.world,settings.temporal.camera);
    }
    void cancelHybridNativeAo(){
        if(deferredAo_.token&&deferredAo_.settings.temporal.enabled)
            nativeAoTemporalOwner_.invalidate(deferredAo_.settings.temporal.world,deferredAo_.settings.temporal.camera);
        deferredAo_={};publicationStatus_=hybrid::HybridAoPublicationStatus::Idle;
        nativeOpaqueCandidate_={};nativeDiagnosticFrame_={};nativeAssistFrame_={};
        if(nativeAoPbr_.temporal.enabled)nativeAoTemporalOwner_.invalidate(nativeAoPbr_.temporal.world,nativeAoPbr_.temporal.camera);
        nativeAoRequest_={};nativeAoConsumer_={};nativeAoComposite_={};nativeAoPbr_={};nativeAoStats_={};nativeAoTemporalStats_={};aoBackend_=hybrid::HybridTraceBackend::Disabled;nativeAoMotionIdentity_={};nativeAoMotionRows_={};nativeAoReplayReference_={};}
    bool wantsSpecularGBuffer() const override {
        return (hybridRuntime_ && hybridCoordinator_ && (hybridModes_&1u)) || downstream_.wantsSpecularGBuffer();
    }
    // RT reflection hits are lit by the published LumaWeave lights too (RtReflectionShaders.h rtrLumaLights):
    // the frame carries this view's packet while LumaWeave is on and has sources.
    void acceptRayTracing(const RtFrameResources& frame) override {
        if(hybridNativeRequested_||nativeAoPending())hybridNativeScene_=frame;
        if(!enabled_ || quality_==LumaWeaveQuality::Off || legacyConflict() ||
           !sourcesPublished_ || !rtPacket_ || rtPacket_->lights.empty()) {
            downstream_.acceptRayTracing(frame);
            return;
        }
        RtFrameResources withLuma=frame;
        withLuma.luma=rtPacket_;
        downstream_.acceptRayTracing(withLuma);
    }
    void acceptSpecularGBuffer(gfx::TextureHandle weight,gfx::TextureHandle environment,int w,int h) override {
        hybridWeight_=weight;hybridEnvironment_=environment;hybridSpecW_=w;hybridSpecH_=h;
        downstream_.acceptSpecularGBuffer(weight,environment,w,h);
    }
    void acceptMotionReactiveMask(MotionTextureInput input) override {
        downstream_.acceptMotionReactiveMask(input);
    }
    bool linearScene() const override {return downstream_.linearScene();}
    void requestMacroTileComposition(bool enabled) override {
        downstream_.requestMacroTileComposition(enabled);
    }
    gfx::TextureHandle macroTileCompositionTarget() const override {
        return downstream_.macroTileCompositionTarget();
    }
    macro::ScreenTileHistory* macroTileHistory() override {return downstream_.macroTileHistory();}
    bool screenReflectionRay(float& maxDistance,float& thickness,int& steps) const override {
        return downstream_.screenReflectionRay(maxDistance,thickness,steps);
    }
    bool temporalShadowResolve() const override {return downstream_.temporalShadowResolve();}
    bool temporalColorResolve() const override {return downstream_.temporalColorResolve();}

    // Declared rooms (setReceiverRegions, e.g. LumaHost "region") or else the bounded light grid.
    void receiverBounds(std::vector<std::pair<float3,float3>>& boxes) const override {
        boxes=receiverRegions_;
        float3 mn,mx;
        if(boxes.empty() && producer_.gridBounds(mn,mx))boxes.push_back({mn,mx});
    }
    // Receivers outside these boxes get no light from this pipeline (the shadow geometry is limited to
    // them too, so light past them would leak). Empty = the light grid bounds.
    void setReceiverRegions(std::vector<std::pair<float3,float3>> boxes){receiverRegions_=std::move(boxes);}
    CheckedSurfaceReceiverPlan planCheckedSurfaceReceivers(uint64_t geometryRevision)const override {
        // Pre-scenePass query: never use frame_.eligible, which describes
        // the most recently negotiated view. Require explicit beginView,
        // a fixed PBR tier and an exact host-certified occluder revision.
        if(!checkedReceiverInputs(geometryRevision)||
           material_.valid()||surface_.valid())return {};
        return {sceneToken_,geometryRevision};
    }
    void acceptCheckedSurfaceReceiverFrame(CheckedSurfaceReceiverPlan plan,bool complete)override {
        const bool requested=plan.valid()||checkedGeometry_.requiresChecked()||checkedViewDemand_.required();
        // Strict terrain route deliberately does not reuse independent
        // Luma history until geometry/VT/view continuity is certified.
        // Also invalidate on departure; pending completion cannot revive it.
        if(requested||checkedReceiverPrevious_)producer_.invalidateHistory();
        checkedReceiverPrevious_=requested;
        frame_.checkedReceiversRequested=requested;
        frame_.checkedReceiversComplete=plan.valid()&&complete&&
            plan.sceneToken==sceneToken_&&checkedReceiverInputs(plan.geometryRevision)&&
            frame_.eligible&&material_.valid()&&receiverDepth_.valid()&&
            surface_.valid()&&surfaceReceiverDepth_.valid()&&
            materialToken_==sceneToken_&&surfaceToken_==sceneToken_&&
            materialWidth_==uint32_t(viewWidth_)&&materialHeight_==uint32_t(viewHeight_)&&
            surfaceMaterialWidth_==uint32_t(viewWidth_)&&surfaceMaterialHeight_==uint32_t(viewHeight_);
    }

    bool wantsMaterialReceiverPass() const override {
        return frame_.eligible && !legacyConflict() &&
               !(material_.valid() && materialToken_==sceneToken_);
    }

    gfx::PassDesc materialReceiverPass(int w,int h) override {
        if(!wantsMaterialReceiverPass() || !ensureMaterialTarget(w,h))
            return {};
        gfx::PassDesc p;
        p.colorTarget=materialTarget_;
        p.depthTarget=materialDepth_;
        p.clearColorEnabled=true;
        p.clearDepthEnabled=true;
        p.clearColor[0]=p.clearColor[1]=p.clearColor[2]=0;
        p.clearColor[3]=1; // absent fragments have black albedo, no artificial light
        graphicsUse_.markUsed(lumaWeaveSubmittedFence(*dev_));
        return p;
    }
    void materialReceiverPublished(gfx::TextureHandle texture,int w,int h) override {
        if(texture.valid() && texture.id==materialTarget_.id &&
           w==receiverWidth_ && h==receiverHeight_ && sceneToken_) {
            material_=materialTarget_;
            receiverDepth_=materialDepth_;
            materialWidth_=uint32_t(w);materialHeight_=uint32_t(h);
            materialToken_=sceneToken_;
        }
    }

    bool wantsSurfaceReceiverPass() const override {
        return frame_.eligible && producer_.pbrAvailable() &&
               !legacyConflict() && lumaWeavePbrTier(quality_) &&
               !(surface_.valid() && surfaceToken_==sceneToken_);
    }

    gfx::PassDesc surfaceReceiverPass(int w,int h) override {
        if(!wantsSurfaceReceiverPass() || !ensureSurfaceTarget(w,h))return {};
        gfx::PassDesc p;
        p.colorTarget=surfaceTarget_;
        p.depthTarget=surfaceDepth_;
        p.clearColorEnabled=true;
        p.clearDepthEnabled=true;
        p.clearColor[0]=p.clearColor[1]=p.clearColor[2]=0;
        p.clearColor[3]=1;
        graphicsUse_.markUsed(lumaWeaveSubmittedFence(*dev_));
        return p;
    }
    void surfaceReceiverPublished(gfx::TextureHandle texture,int w,int h) override {
        if(texture.valid() && texture.id==surfaceTarget_.id &&
           w==surfaceWidth_ && h==surfaceHeight_ && sceneToken_) {
            surface_=surfaceTarget_;
            surfaceReceiverDepth_=surfaceDepth_;
            surfaceMaterialWidth_=uint32_t(w);
            surfaceMaterialHeight_=uint32_t(h);
            surfaceToken_=sceneToken_;
        }
    }

    gfx::PassDesc scenePass(const gfx::PassDesc& out,int w,int h) override {
        hybridNativeScene_={};nativeAoStats_={};nativeAoTemporalStats_={};aoBackend_=hybrid::HybridTraceBackend::Disabled;nativeAoMotionIdentity_={};nativeAoMotionRows_={};nativeAoReplayReference_={};
        hybridSurface_={};hybridWeight_={};hybridEnvironment_={};hybridEncoded_=false;hybridCompositedModes_=0;
        collectRetiredTextures();
        if(!sceneToken_)sceneToken_=++autoViewSerial_;
        // Each view must explicitly populate its material side channel; a
        // different viewport's cached albedo must never be reused.
        if(materialToken_!=sceneToken_) {
            material_={};receiverDepth_={};materialWidth_=materialHeight_=0;materialToken_=0;
        }
        if(surfaceToken_!=sceneToken_) {
            surface_={};surfaceReceiverDepth_={};
            surfaceMaterialWidth_=surfaceMaterialHeight_=0;surfaceToken_=0;
        }
        scene_=downstream_.scenePass(out,w,h);
        viewWidth_=w;viewHeight_=h;
        // The current GPU RHI exposes last-completed WHOLE-frame timing only,
        // not LumaWeave stage time. Adapt conservatively; never drop lights.
        if(adaptiveEnabled_ && enabled_ && quality_!=LumaWeaveQuality::Off && dev_) {
            const double ms=dev_->gpuFrameMs();
            if(adaptive_.observe(float(ms),ms>0.0))
                quality_=adaptive_.quality();
        }
        frame_={};
        frame_.checkedReceiversRequested=checkedGeometry_.requiresChecked()||checkedViewDemand_.required();
        frame_.lastGpuCompletion=producer_.poll();
        // Metal compositor must NEVER sample the source depth texture while
        // it is simultaneously attached as a depth target. Use a separate,
        // throwaway depth attachment with compatible dimensions.
        // Do not allocate an HDR compositor depth attachment for a disabled,
        // unsupported or source-incomplete view. In particular a GLES/mobile
        // fallback may call scenePass every frame while Metal Luma is off.
        const bool eligibleInputs=enabled_ && quality_!=LumaWeaveQuality::Off &&
                                  ready() && downstream_.linearScene() &&
                                  scene_.colorTarget.valid() && scene_.depthTarget.valid() &&
                                  w>0 && h>0 && uint32_t(w)<=16384 && uint32_t(h)<=16384 &&
                                  sourcesPublished_ && geometryPublished_ && producer_.geometryCurrentForScene(sceneToken_) &&
                                  (!checkedViewDemand_.required()||checkedReceiverInputs(checkedViewDemand_.revision()));
        // No source at all (e.g. a light region outside the view): nothing to
        // add, so no receiver passes, compute or composite this frame.
        frame_.idle=eligibleInputs && producer_.sourceCount()==0;
        const bool depthReady=eligibleInputs && !frame_.idle &&
            ((composeDepth_.valid() && depthWidth_==w && depthHeight_==h) ||
             makeComposeDepth(w,h));
        frame_.eligible=depthReady;
        return scene_;
    }

    // Renderer3D::resolvePostFx has already ended the full HDR scene pass.
    // The compute writes and additive pass are encoded before the downstream
    // tonemapping/presentation. No read/write feedback: additive blending only.
    void resolve(gfx::Device& device,const gfx::PassDesc& out,
                 const PostFrame& frame) override {
        nativeBatchEncoded_=false;
        if(nativeBatchPending_ && hybridNativeRequested_ && hybridNativeScene_.available && &device==dev_) {
            nativeBatchEncoded_=hybrid::encodeHybridNativeBatch(device,hybridNativeScene_,nativeQuery_,nativePack_,nativeFuse_,nativeBatch_,nativeParams_,nativeBudget_,[&](){return device.gpuHealthy();});
        }
        nativeBatchPending_=false;
        // Move the one-shot consumer out before invoking it; no stale request
        // or output survives an unavailable scene or a rejected dispatch.
        // PBR capture is only legal during the opaque pass. If it was not
        // admitted (MRT conflict, allocation/device failure), skip this view.
        if(deferredAo_.token||nativeAoPbr_.valid())cancelHybridNativeAo();
        if(nativeAoPending()) {
            nativeAoStats_={};
            auto consumer=std::move(nativeAoConsumer_);
            nativeAoConsumer_={};
            const auto composite=nativeAoComposite_;nativeAoComposite_={};
            const auto request=nativeAoRequest_;nativeAoRequest_={};
            if(&device==dev_ && downstream_.linearScene() && viewWidth_>0 && viewHeight_>0 &&
               frame.width==viewWidth_ && frame.height==viewHeight_ &&
               hybridSurface_.valid() && hybridSurfaceW_==viewWidth_ && hybridSurfaceH_==viewHeight_ &&
               request.width<=uint32_t(viewWidth_) && request.height<=uint32_t(viewHeight_) &&
               (!composite.exactLobe || (composite.sceneToken==sceneToken_ && composite.width==uint32_t(viewWidth_) && composite.height==uint32_t(viewHeight_)))) {
                const auto receiver=makeNativeAoReceiver(device,frame.viewProj,request,
                    uint32_t(viewWidth_),uint32_t(viewHeight_));
                nativeAoStats_=nativeAoOwner_.run(device,hybridNativeScene_,scene_.depthTarget,
                    hybridSurface_,receiver,request,++nativeAoFrame_,
                    [&](gfx::Device& d,hybrid::HybridLightingBuffer ao,uint32_t w,uint32_t h){
                        if(composite.exactLobe)return composeNativeAo(d,ao,receiver,composite,w,h,scene_.colorTarget,scene_.depthTarget,hybridSurface_);
                        return consumer && consumer(d,ao,w,h);
                    });
            }
        }
        last_=frame_;
        const bool sameMaterial=material_.valid() && receiverDepth_.valid() && materialToken_==sceneToken_ &&
            materialWidth_==uint32_t(viewWidth_) &&
            materialHeight_==uint32_t(viewHeight_);
        last_.materialMissing=!sameMaterial;
        last_.legacyConflict=legacyConflict();
        last_.exclusive=!last_.legacyConflict;
        if(frame_.idle && !last_.legacyConflict && !frame_.checkedReceiversRequested)
            last_.composited=true; // exact: zero contribution (ordinary route)
        if(frame_.eligible && sameMaterial && !last_.legacyConflict &&
           (!frame_.checkedReceiversRequested||frame_.checkedReceiversComplete) &&
           &device==dev_ && int(frame.width)==viewWidth_ &&
           int(frame.height)==viewHeight_) {
            last_.quality=LumaWeaveQualityPolicy::choose(quality_,uint32_t(viewWidth_),
                uint32_t(viewHeight_),producer_.sourceCount(),producer_.settings(),
                producer_.worstCandidates(),producer_.worstShadowCasters());
            gfx::TextureHandle direct;
            bool shaded=false;
            const bool currentSurface=surface_.valid() && surfaceReceiverDepth_.valid() &&
                surfaceToken_==sceneToken_ &&
                surfaceMaterialWidth_==uint32_t(viewWidth_) &&
                surfaceMaterialHeight_==uint32_t(viewHeight_);
            last_.surfaceAvailable=currentSurface;
            LumaWeaveScreenMetal::SurfaceInputs materialSurface;
            if(currentSurface && producer_.pbrAvailable() && lumaWeavePbrTier(quality_)) {
                materialSurface={material_,surface_,surfaceReceiverDepth_};
            }
            const auto& decision=last_.quality;
            device.setGpuPassLabel("luma.direct");
            if((!frame_.checkedReceiversRequested||materialSurface.complete())&&
               decision.admitted && !producer_.busy() &&
               producer_.resize(decision.width,decision.height)) {
                last_.submission=producer_.dispatch(scene_.depthTarget,
                    uint32_t(viewWidth_),uint32_t(viewHeight_),
                    frame.viewProj.inverse(),frame.viewProj,
                    frame.cameraPos,decision.samples,uint32_t(++frameCounter_),
                    materialSurface,objectVelocity_,sceneToken_);
                last_.objectVelocity=last_.submission.encoded && objectVelocity_.valid();
                if(last_.submission.encoded) {
                    encodedWithVelocity_=objectVelocity_.valid();
                    direct=producer_.encodedOutput(last_.submission.serial);
                    shaded=last_.submission.materialShaded;
                }
            } else {
                // The previous confirmed color is immutable while another
                // ping-pong slot is in flight. Reuse only for the EXACT view
                // matrix and eye, never with a camera cut or changed sources.
                last_.gpuBusy=producer_.busy();
                if(!frame_.checkedReceiversRequested&&producer_.canReuseConfirmedFor(frame.viewProj,frame.cameraPos)) {
                    direct=producer_.confirmedOutput();
                    shaded=producer_.confirmedShaded();
                    last_.reusedPrevious=direct.valid();
                    // The reused result carries the history of its own dispatch.
                    last_.objectVelocity=last_.reusedPrevious && encodedWithVelocity_;
                }
            }
            device.setGpuPassLabel("luma.compose");
            if(direct.valid()) {
                last_.materialShaded=shaded;
                const bool encoded=additiveCompose(device,direct,shaded);
                if(last_.submission.gpuCasterStatusGated)last_.gpuCasterCompositionEncoded=encoded;
                else last_.composited=encoded;
            }
        }
        // Portable backends keep the authored downstream PRISMA effects.
        // Do not attempt Metal/Vulkan-only hybrid compute on GLES/GL.
        const bool hybridComputeBackend =
            device.info().backend==gfx::Backend::Metal || device.info().backend==gfx::Backend::Vulkan;
        if(hybridComputeBackend && device.supportsCompute() && device.gpuHealthy() &&
           hybridRuntime_ && hybridPipelines_ && hybridModes_ && downstream_.linearScene() &&
           hybridSurface_.valid() && hybridSurfaceW_==viewWidth_ && hybridSurfaceH_==viewHeight_ &&
           scene_.depthTarget.valid() && scene_.colorTarget.valid()) {
            hybridEncoded_=hybridRuntime_->run(device,*hybridPipelines_,scene_.depthTarget,
                hybridSurface_,scene_.colorTarget,hybridUniforms_,hybridBudget_,hybridModes_);
        }
        if(hybridEncoded_ && hybridCoordinator_ && hybridCompositeOutput_.valid() &&
           hybridCompositeOutput_.id!=scene_.colorTarget.id) {
            auto inputs=hybridCompositeInputs_;inputs.scene=scene_.colorTarget;
            inputs.depth=scene_.depthTarget;inputs.surface=hybridSurface_;
            if(hybridSpecW_==viewWidth_ && hybridSpecH_==viewHeight_ && hybridWeight_.valid() && hybridEnvironment_.valid()) {
                inputs.specularWeight=hybridWeight_;inputs.environment=hybridEnvironment_;
            }
            if(sameMaterial)inputs.material=material_;
            // Do not replace environment twice when downstream owns RT reflections.
            uint32_t modes=hybridModes_;
            if(downstream_.wantsRayTracedReflections())modes&=~1u;
            auto result=hybrid::compositeView(device,*hybridCoordinator_,*hybridRuntime_,inputs,
                hybridCompositeOutput_,uint32_t(viewWidth_),uint32_t(viewHeight_),modes);
            if(result.encoded && device.copyColor(hybridCompositeOutput_,scene_.colorTarget))
                hybridCompositedModes_=result.modes;
        }
        hybridCoordinator_=nullptr;hybridCompositeInputs_={};hybridCompositeOutput_={};
        hybridRuntime_=nullptr;hybridPipelines_=nullptr;hybridSurface_={};
        // Do not bypass existing ScreenLighting, PostFx, HUD or UI pipeline.
        device.setGpuPassLabel("post");
        downstream_.resolve(device,out,frame);
        // Reset token so even an automatic caller begins a distinct frame.
        checkedGeometry_.leaveView();checkedViewDemand_.reset();
        sceneToken_=0;objectVelocity_={};
        material_={};receiverDepth_={};materialToken_=0;
        surface_={};surfaceReceiverDepth_={};surfaceToken_=0;
    }

private:
    bool nativeAoPending() const {return deferredAo_.token||bool(nativeAoConsumer_)||nativeAoComposite_.exactLobe||nativeAoPbr_.valid();}
    static hybrid::HybridAoReceiverParams makeNativeAoReceiver(gfx::Device& d,const mat4& vp,
        const hybrid::HybridAoViewRequest& request,uint32_t w,uint32_t h,const hybrid::HybridAoReceiverRegion& region={}) {
        hybrid::HybridAoReceiverParams receiver{};
        const auto inv=vp.inverse();
        std::memcpy(receiver.inverseViewProjection,inv.m,sizeof receiver.inverseViewProjection);
        receiver.dimensions[0]=request.width;receiver.dimensions[1]=request.height;
        receiver.dimensions[2]=w;receiver.dimensions[3]=h;
        receiver.settings[0]=request.radius;receiver.settings[1]=request.bias;
        receiver.settings[2]=request.epsilon;receiver.settings[3]=request.clearDepth;
        receiver.flags[2]=region.enabled?1u:0u;receiver.flags[3]=region.boundedY?1u:0u;
        std::copy(region.bounds.begin(),region.bounds.end(),receiver.receiverBounds);
        std::copy(region.yBounds.begin(),region.yBounds.end(),receiver.receiverYBounds);
        receiver.flags[0]=d.info().renderTargetFlipY?1u:0u;
        receiver.flags[1]=d.info().clipDepthZeroToOne?1u:0u;
        return receiver;
    }
    bool composeNativeAo(gfx::Device& d,hybrid::HybridLightingBuffer ao,
                         const hybrid::HybridAoReceiverParams& receiver,
                         const hybrid::HybridAoCompositeInput& input,uint32_t w,uint32_t h,
                         gfx::TextureHandle color,gfx::TextureHandle depth,gfx::TextureHandle surface,bool temporal=false) {
        if(!nativeAoCompositePipeline_.valid())nativeAoCompositePipeline_=hybrid::createHybridAoComposite(d);
        if(!nativeAoCompositePipeline_.valid())return false;
        hybrid::HybridAoCompositeUniforms u{};
        std::memcpy(u.inverseViewProjection,receiver.inverseViewProjection,sizeof u.inverseViewProjection);
        u.extent[0]=input.width;u.extent[1]=input.height;u.extent[2]=w;u.extent[3]=h;
        u.settings[0]=input.strength;u.settings[1]=input.worldPlaneTolerance;
        u.settings[2]=input.worldDistanceTolerance;u.settings[3]=input.normalThreshold;
        u.flags[0]=receiver.flags[0];u.flags[1]=receiver.flags[1];u.flags[2]=input.darkenOnly?1u:0u;u.flags[3]=temporal?1u:0u;u.depthSettings[0]=receiver.settings[3];u.depthSettings[1]=input.referenceSurface.valid()?1.f:0.f;
        u.depthSettings[2]=input.receiverRegion.enabled?1.f:0.f;
        u.depthSettings[3]=input.receiverRegion.boundedY?1.f:0.f;
        std::copy(input.receiverRegion.bounds.begin(),input.receiverRegion.bounds.end(),u.receiverBounds);
        std::copy(input.receiverRegion.yBounds.begin(),input.receiverRegion.yBounds.end(),u.receiverYBounds);
        // Fence the pipeline even if dispatch or copy fails after encoding.
        graphicsUse_.markUsed(lumaWeaveSubmittedFence(d));
        if(!hybrid::dispatchHybridAoComposite(d,nativeAoCompositePipeline_,color,
             depth,surface,ao,input,u))return false;
        return d.copyColor(input.output,color);
    }
    gfx::ComputeHandle nativeAoCompositePipeline_{};
    hybrid::HybridAoCompositeInput nativeAoComposite_{};
    hybrid::HybridAoPbrSettings nativeAoPbr_{};
    hybrid::HybridAoOwner nativeAoOwner_;
    hybrid::HybridAoSoftwareOwner softwareAoOwner_;
    struct DeferredAo {hybrid::HybridAoViewRequest request{};hybrid::HybridAoPbrSettings settings{};uint64_t token{},budget{},buildWork{};};
    DeferredAo deferredAo_{};
    hybrid::HybridAoGeometryRing aoGeometryRing_;
    hybrid::HybridAoGpuGeometryOwner aoGpuGeometryOwner_;
    hybrid::HybridAoRegionalOwner aoRegionalOwner_;
    hybrid::HybridAoNativeOpaqueOwner nativeOpaqueOwner_;
    hybrid::HybridAoNativeDiagnosticOwner nativeDiagnostic_;
    hybrid::HybridAoNativeAssistOwner nativeAssist_;
    hybrid::HybridAoNativeAssistAdaptive nativeAssistAdaptive_;
    hybrid::HybridAoNativeOpaquePublication nativeOpaqueCandidate_{};
    hybrid::HybridAoNativeDiagnosticReport nativeDiagnosticFrame_{};
    hybrid::HybridAoNativeAssistReport nativeAssistFrame_{};
    hybrid::HybridAoPublicationStatus publicationStatus_{hybrid::HybridAoPublicationStatus::Idle};
    hybrid::HybridTraceBackend aoBackend_{hybrid::HybridTraceBackend::Disabled};
    hybrid::HybridAoTemporalOwner nativeAoTemporalOwner_;
    hybrid::HybridAoRigidMotionOwner nativeAoRigidMotionOwner_;
    gfx::TextureHandle nativeAoMotionIdentity_{},nativeAoReplayReference_{};
    std::span<const hybrid::HybridAoRigidMotionRow> nativeAoMotionRows_{};
    hybrid::HybridAoTemporalResult nativeAoTemporalStats_{};
    hybrid::HybridAoViewRequest nativeAoRequest_{};
    NativeAoConsumer nativeAoConsumer_{};
    hybrid::HybridAoFrameResult nativeAoStats_{};
    uint32_t nativeAoFrame_{};
    hybrid::HybridTraceFrameBuffers nativeBatch_{};
    gfx::ComputeHandle nativeQuery_{},nativePack_{},nativeFuse_{};
    hybrid::HybridNativePackParams nativeParams_{};
    uint64_t nativeBudget_{};
    bool nativeBatchPending_{},nativeBatchEncoded_{};
    bool hybridNativeRequested_{};
    RtFrameResources hybridNativeScene_{};
    const hybrid::HybridCoordinator* hybridCoordinator_{};
    hybrid::CompositeInputs hybridCompositeInputs_{};
    gfx::TextureHandle hybridCompositeOutput_{},hybridWeight_{},hybridEnvironment_{};
    int hybridSpecW_{},hybridSpecH_{};
    uint32_t hybridCompositedModes_{};
    hybrid::HybridViewRuntime* hybridRuntime_{};
    const hybrid::HybridPipelines* hybridPipelines_{};
    hybrid::FusedUniforms hybridUniforms_{};
    gfx::TextureHandle hybridSurface_{};
    int hybridSurfaceW_{},hybridSurfaceH_{};
    uint32_t hybridBudget_{},hybridModes_{};
    bool hybridEncoded_{};
    bool checkedReceiverBaseInputs()const {
        return sceneToken_&&ready()&&dev_->gpuHealthy()&&dev_->gpuSubmissionFence()&&
            enabled_&&!adaptiveEnabled_&&lumaWeavePbrTier(quality_)&&producer_.pbrAvailable()&&
            sourcesPublished_&&!producer_.busy()&&producer_.sourceCount()!=0&&
            legacy_.count()==0&&!legacy_.hasStaticLightGrid()&&!composeWithStaticGrid_&&
            downstream_.active()&&downstream_.supportsLegacyLocalSurfaceLighting();
    }
    bool checkedReceiverInputs(uint64_t revision)const {
        return revision&&checkedViewDemand_.admits(revision)&&checkedReceiverBaseInputs()&&geometryPublished_&&producer_.geometryRevision()==revision&&
            checkedGeometry_.allowsChecked({sceneToken_,revision})&&producer_.geometryCurrentForScene(sceneToken_);
    }
    bool legacyConflict() const {
        return legacy_.count()!=0 ||
               (legacy_.staticPointLightsActive() && !composeWithStaticGrid_);
    }
    bool ensureMaterialTarget(int w,int h) {
        if(!dev_ || w<=0 || h<=0)return false;
        if(materialTarget_.valid() && materialDepth_.valid() &&
           receiverWidth_==w && receiverHeight_==h)return true;
        if(producer_.busy())return false;
        const size_t previousCount=size_t(materialTarget_.valid())+
                                   size_t(materialDepth_.valid());
        if(!retiredTextures_.prepare(previousCount))return false;
        gfx::TextureDesc materialDesc;
        materialDesc.width=w;materialDesc.height=h;
        materialDesc.format=gfx::PixelFormat::RGBA16F;
        materialDesc.filter=gfx::Filter::Nearest;
        materialDesc.renderTarget=true;
        materialDesc.label="LumaWeave linear baseColor and metallic receiver";
        const auto newMaterial=dev_->createTexture(materialDesc);
        if(!newMaterial.valid())return false;
        gfx::TextureDesc depthDesc=materialDesc;
        depthDesc.format=gfx::PixelFormat::Depth;
        depthDesc.label="LumaWeave material receiver depth";
        const auto newDepth=dev_->createTexture(depthDesc);
        if(!newDepth.valid()) {
            dev_->destroyTexture(newMaterial);return false;
        }
        const uint64_t fence=lumaWeaveSubmittedFence(*dev_);
        retiredTextures_.retire(materialTarget_,fence);
        retiredTextures_.retire(materialDepth_,fence);
        materialTarget_=newMaterial;materialDepth_=newDepth;
        receiverWidth_=w;receiverHeight_=h;
        return true;
    }
    bool ensureSurfaceTarget(int w,int h) {
        if(!dev_||w<=0||h<=0)return false;
        if(surfaceTarget_.valid() && surfaceDepth_.valid() &&
           surfaceWidth_==w && surfaceHeight_==h)return true;
        if(producer_.busy())return false;
        const size_t previousCount=size_t(surfaceTarget_.valid())+
                                   size_t(surfaceDepth_.valid());
        if(!retiredTextures_.prepare(previousCount))return false;
        gfx::TextureDesc desc;
        desc.width=w;desc.height=h;
        desc.format=gfx::PixelFormat::RGBA16F;
        desc.filter=gfx::Filter::Nearest;
        desc.renderTarget=true;
        desc.label="LumaWeave PBR surface normal and roughness";
        const auto next=dev_->createTexture(desc);
        if(!next.valid())return false;
        desc.format=gfx::PixelFormat::Depth;
        desc.label="LumaWeave PBR surface receiver depth";
        const auto depth=dev_->createTexture(desc);
        if(!depth.valid()){dev_->destroyTexture(next);return false;}
        const uint64_t fence=lumaWeaveSubmittedFence(*dev_);
        retiredTextures_.retire(surfaceTarget_,fence);
        retiredTextures_.retire(surfaceDepth_,fence);
        surfaceTarget_=next;surfaceDepth_=depth;
        surfaceWidth_=w;surfaceHeight_=h;
        return true;
    }

    bool makeComposeDepth(int w,int h) {
        if(!dev_ || producer_.busy() || w<=0 || h<=0)return false;
        if(!retiredTextures_.prepare(size_t(composeDepth_.valid())))return false;
        gfx::TextureDesc td;
        td.width=w;td.height=h;
        td.format=gfx::PixelFormat::Depth;
        td.filter=gfx::Filter::Nearest;
        td.renderTarget=true;
        td.label="LumaWeave HDR compositing depth (not sampled)";
        const auto next=dev_->createTexture(td);
        if(!next.valid())return false;
        const uint64_t fence=lumaWeaveSubmittedFence(*dev_);
        retiredTextures_.retire(composeDepth_,fence);
        composeDepth_=next;depthWidth_=w;depthHeight_=h;
        return true;
    }

    bool additiveCompose(gfx::Device& d,gfx::TextureHandle direct,
                         bool materialShaded) {
        if(!pipeline_.valid()||!scene_.colorTarget.valid()||
           !scene_.depthTarget.valid()||!direct.valid())return false;
        struct Params {float4 options;};
        const Params opts{{d.info().renderTargetFlipY?1.f:0.f,.008f,1.f,
                           materialShaded?1.f:0.f}};
        gfx::PassDesc p=scene_;
        p.depthTarget=composeDepth_; // must differ from sampled scene_.depthTarget
        p.clearColorEnabled=false;
        p.clearDepthEnabled=true;
        graphicsUse_.markUsed(lumaWeaveSubmittedFence(*dev_));
        d.beginPass(p);
        d.setViewport({0,0,viewWidth_,viewHeight_});
        d.setPipeline(pipeline_);
        d.setVertexBuffer(vertex_);
        d.setUniforms(0,&opts,sizeof(opts));
        d.setTexture(0,direct);
        d.setTexture(1,material_);
        d.setTexture(2,scene_.depthTarget);
        d.setTexture(3,receiverDepth_);
        d.draw(3);
        d.endPass();
        return true;
    }

    PostProcess& downstream_;
    LightSystem& legacy_;
    LumaWeaveScreenMetal producer_;
    LumaWeaveTextureRetirement retiredTextures_;
    LumaWeaveGraphicsUseGate graphicsUse_;
    gfx::Device* dev_=nullptr;
    gfx::ShaderHandle shader_{};
    gfx::PipelineHandle pipeline_{};
    gfx::BufferHandle vertex_{};
    std::vector<std::pair<float3,float3>> receiverRegions_;
    gfx::TextureHandle composeDepth_{},materialTarget_{},materialDepth_{};
    gfx::TextureHandle surfaceTarget_{},surfaceDepth_{};
    int depthWidth_=0,depthHeight_=0;
    int receiverWidth_=0,receiverHeight_=0;
    int surfaceWidth_=0,surfaceHeight_=0;
    gfx::PassDesc scene_{};
    gfx::TextureHandle material_{},receiverDepth_{};
    gfx::TextureHandle objectVelocity_{}; // borrowed for the current frame only
    bool encodedWithVelocity_=false;       // the last encoded dispatch had object velocity
    gfx::TextureHandle surface_{},surfaceReceiverDepth_{};
    uint32_t materialWidth_=0,materialHeight_=0;
    uint32_t surfaceMaterialWidth_=0,surfaceMaterialHeight_=0;
    int viewWidth_=0,viewHeight_=0;
    uint64_t sceneToken_=0,materialToken_=0,surfaceToken_=0,frameCounter_=0,autoViewSerial_=0;
    bool enabled_=false,sourcesPublished_=false,geometryPublished_=false,aoOnly_=false;
    std::shared_ptr<const LumaGpuInputPacket> rtPacket_;
    LumaWeaveQuality quality_=LumaWeaveQuality::Balanced;
    LumaWeaveQuality requestedQuality_=LumaWeaveQuality::Balanced;
    LumaWeaveAdaptiveBudget adaptive_{};
    bool adaptiveEnabled_=false;
    bool composeWithStaticGrid_=false,checkedReceiverPrevious_=false;
    CheckedSurfaceOccluderPublication checkedGeometry_;
    LumaCheckedViewDemand checkedViewDemand_;
    FrameStats frame_{},last_{};
};

} // namespace aiverse::render
