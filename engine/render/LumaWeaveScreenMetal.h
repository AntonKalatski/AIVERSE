// LumaWeave screen-space direct-light + denoiser runtime (Metal, Vulkan).
// Vulkan uses the GLSL kernels of LumaWeaveVulkanShaders.h on the
// TextureResources compute layout; clusters and candidate indices share one
// storage buffer there (four buffer bindings).
// Explicit HDR DEPTH input only; no implicit G-buffer or legacy light ownership.
// One command buffer orders direct compute -> denoise compute -> (optional)
// composition. GPU readback fence acknowledges the batch on a later frame.
// The immediate encodedOutput(serial) may ONLY be read by an encoder appended
// to that SAME command buffer. Outside this case use confirmedOutput().
// Mutations/resizing/destruction are refused while a batch is in flight.
#pragma once
#include <cstdlib>
#include "LumaWeaveGpuPacket.h"
#include "LumaWeaveShadowGpuUpload.h"
#include "LumaWeaveShadowKernel.h"
#include "LumaWeaveShadowDiagnostics.h"
#include "LumaWeaveFullscreenMetalShader.h"
#include "LumaWeavePbrMetalShader.h"
#include "LumaWeaveDenoiseMetalShader.h"
#include "LumaWeaveVulkanShaders.h"
#include "GiGpuBvh.h"
#include "GiGpuBvhValidator.h"
#include "LumaWeavePagedGeometryUpload.h"
#include "GiGpuCasterRefitMetal.h"
#include "LumaWeaveTextureRetirement.h"
#include "../gfx/Gfx.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::render {

struct LumaScreenSettings {
    uint32_t maxPixels=16384;
    uint32_t maxSamples=4;
    uint64_t maxCandidateEvaluations=24000000;
    float maxHistoryWeight=.86f;
    float normalAgreement=.90f;
    float depthThreshold=.007f;
    float spatialDepthTolerance=.004f;
    float historyColorClamp=2.0f;
    float cameraCutMetres=2.0f;
    // Accepts the Exact estimator (dispatch samples = 0): full candidate
    // evaluation, per-candidate shadow rays, passthrough "denoise".
    bool exact=false;
};

class LumaWeaveScreenMetal {
public:
    static constexpr uint32_t kMarker=0x4c534d46u; // "LSMF"
    static constexpr uint32_t kAbsolutePixelCap=3840u*2160u; // Exact runs at view resolution

    struct ScreenParams {
        mat4 invVP{};
        float4 eye{};                       // world xyz, w=Metal texture Y-flip
        float4 resolution{};                // low W/H, scene W/H
        LumaGpuGridUniforms grid{};
        std::array<uint32_t,4> control{};    // nodes, seed, low W, reserved
        mat4 prevVP{};                      // Exact half-res shadows: previous ratio pass view
        float4 prevEye{};                   // its eye, w = history valid
    };
    struct DenoiseParams {
        ScreenParams current{};
        mat4 prevVP{};
        float4 history{};                   // enabled, blend, normal dot, depth diff
        float4 spatial{};                   // depth diff, RGB clamp, camera cut, spare
    };
    static_assert(sizeof(ScreenParams)==256);
    static_assert(sizeof(DenoiseParams)==352);

    struct SurfaceInputs {
        gfx::TextureHandle material{};      // RGB baseColor, A metallic
        gfx::TextureHandle normalRoughness{}; // signed world normal, roughness
        gfx::TextureHandle depth{};         // same view, independent receiver depth
        bool any() const {return material.valid()||normalRoughness.valid()||depth.valid();}
        bool complete() const {return material.valid()&&normalRoughness.valid()&&depth.valid();}
    };
    struct Submission {
        bool encoded=false,fenceQueued=false;
        uint64_t serial=0;
        uint64_t sourceRevision=0,geometryRevision=0;
        uint32_t width=0,height=0,samples=0;
        uint64_t maximumShadowRays=0;
        uint64_t maximumCandidateEvaluations=0;
        bool materialShaded=false; // true = already BRDF reflected, no albedo multiply
        bool gpuCasterStatusGated=false,gpuCasterStatusReadbackQueued=false;
        bool virtualShadows=false; // hybrid kernel encoded, not a measured hit count
        bool shadowCountersQueued=false;
    };
    struct Completion {
        bool completed=false,success=false;
        uint64_t serial=0;
        bool gpuCasterStatusGated=false,gpuCasterStatusKnown=false;
        uint32_t gpuCasterStatus=0; // meaningful only when Known; success requires exact complete
    };

    LumaWeaveScreenMetal()=default;
    LumaWeaveScreenMetal(const LumaWeaveScreenMetal&)=delete;
    LumaWeaveScreenMetal& operator=(const LumaWeaveScreenMetal&)=delete;
    ~LumaWeaveScreenMetal(){(void)shutdown();}

    bool initialize(gfx::Device& dev,LumaScreenSettings settings={}) {
        if(!shutdown())return false;
        const auto backend=dev.info().backend;
        if((backend!=gfx::Backend::Metal && backend!=gfx::Backend::Vulkan) || !dev.supportsCompute() ||
           !dev.supports(gfx::PixelFormat::RGBA16F) || !validate(settings))
            return false;
        auto direct=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_FULLSCREEN,luma_vk::kDirect,
                                       "LumaWeave screen direct"});
        if(!direct.valid())return false;
        auto denoise=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_DENOISE,luma_vk::kDenoise,
                                        "LumaWeave screen denoiser"});
        if(!denoise.valid()){dev.destroyCompute(direct);return false;}
        // Optional PBR shader: failure does not disable existing diffuse path.
        auto pbr=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR,luma_vk::kDirectPbr,
                                     "LumaWeave screen direct GGX"});
        gfx::ComputeHandle pbrDenoise{};
        if(pbr.valid()) {
            pbrDenoise=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_DENOISE_PBR,
                luma_vk::kDenoisePbr,"LumaWeave GGX surface-normal temporal resolve"});
            if(!pbrDenoise.valid()){dev.destroyCompute(pbr);pbr={};}
        }
        dev_=&dev;vulkan_=backend==gfx::Backend::Vulkan;
        // Metal: one queue, tracked resources, command buffers retain what they bind. GPU work therefore
        // runs in submission order and a later frame's dispatch may read the slot an earlier, still
        // running dispatch writes: the CPU need not wait for it (AIVERSE_LUMA_QUEUE_ORDERED=0: the old wait).
        {const char* q=std::getenv("AIVERSE_LUMA_QUEUE_ORDERED");queueOrdered_=backend==gfx::Backend::Metal&&!(q&&*q=='0');}direct_=direct;denoise_=denoise;
        pbr_=pbr;pbrDenoise_=pbrDenoise;settings_=settings;
        const uint32_t marker=kMarker;
        marker_=allocate(sizeof marker,&marker);
        lightBuffer_=allocate(sizeof(LumaGpuLight),nullptr);
        clusterBuffer_=allocate(sizeof(LumaGpuClusterEntry),nullptr);
        indexBuffer_=allocate(sizeof(uint32_t),nullptr);
        triangleBuffer_=allocate(sizeof(GiGpuBvhTri),nullptr);
        nodeBuffer_=allocate(sizeof(GiGpuBvhNode),nullptr);
        if(!marker_.valid() || !lightBuffer_.valid() || !clusterBuffer_.valid() ||
           !indexBuffer_.valid() || !triangleBuffer_.valid() || !nodeBuffer_.valid()) {
            (void)shutdown();
            return false;
        }
        return true;
    }

    // The host must have proven graphics GPU idle before destroying ACTIVE
    // resources. Resized resources are separately quarantined until a real
    // completion fence or explicit drainAfterGpuIdle().
    bool shutdown() {
        if(pending_ || retiredTextures_.pendingCount() ||
           !graphicsReaders_.canRelease(dev_?lumaWeaveCompletedFence(*dev_):0))
            return false;
        if(!vsmShadowUpload_.canRelease()||!pagedGeometry_.shutdown())return false;
        if(!vsmShadowUpload_.shutdown())return false;
        if(dev_) {
            for(auto b:{marker_,lightBuffer_,clusterBuffer_,indexBuffer_,triangleBuffer_,nodeBuffer_})
                if(b.valid())dev_->destroyBuffer(b);
            for(auto t:{raw_,filtered_[0],filtered_[1],normalDepth_[0],normalDepth_[1],ratio_[0],ratio_[1]})
                if(t.valid())dev_->destroyTexture(t);
            if(direct_.valid())dev_->destroyCompute(direct_);
            if(denoise_.valid())dev_->destroyCompute(denoise_);
            if(pbr_.valid())dev_->destroyCompute(pbr_);
            if(pbrDenoise_.valid())dev_->destroyCompute(pbrDenoise_);
            for(auto h:vsmDirect_)if(h.valid())dev_->destroyCompute(h);
            for(auto h:{casterExpand_,casterRefit_,pbrCaster_,pbrAlpha_,pbrAlphaCaster_,pbrRelief_,pbrReliefCaster_,pbrTerrainRelief_,pbrTerrainReliefCaster_,clusterCasterScan_,clusterCasterExpand_})
                if(h.valid())dev_->destroyCompute(h);
        }
        vsmDirect_={};vsmAttempted_={};vsmCounters_.clear();vsmDiagnostics_=false;
        dev_=nullptr;vulkan_=false;direct_={};denoise_={};pbr_={};pbrDenoise_={};marker_={};
        lightBuffer_={};clusterBuffer_={};indexBuffer_={};
        triangleBuffer_={};nodeBuffer_={};
        casterExpand_={};casterRefit_={};pbrCaster_={};pbrAlpha_={};pbrAlphaCaster_={};pbrRelief_={};pbrReliefCaster_={};pbrTerrainRelief_={};pbrTerrainReliefCaster_={};gpuCasterStamp_={};alphaStamp_={};reliefGeometry_=false;terrainReliefGeometry_=false;
        clusterCasterScan_={};clusterCasterExpand_={};
        raw_={};ratio_[0]=ratio_[1]={};ratioHistory_=false;for(auto& t:filtered_)t={};for(auto& t:normalDepth_)t={};
        sourcePacket_={};settings_={};worstCandidates_=worstShadowCasters_=0;
        sourcesReady_=geometryReady_=historyValid_=false;pagedGeometryActive_=false;
        confirmedShaded_=pendingShaded_=false;
        sourceRevision_=geometryRevision_=serial_=pendingSerial_=0;
        pendingProducesHistory_=false;
        width_=height_=confirmedWidth_=confirmedHeight_=0;
        nodeCount_=0;confirmedIndex_=pendingIndex_=0;
        graphicsReaders_.afterGpuIdle();
        return true;
    }

    size_t pendingRetiredTextures() const { return retiredTextures_.pendingCount(); }
    size_t unfencedRetiredTextures() const { return retiredTextures_.unfencedCount(); }
    // Only the backend's contiguous submitted/completed GPU timeline counts.
    // The compute completion marker is insufficient for HDR draw sampling.
    size_t collectRetiredTextures() {
        if(!dev_)return 0;
        vsmCounters_.collect(*dev_);
        vsmShadowUpload_.collect(*dev_);
        return retiredTextures_.collect(lumaWeaveCompletedFence(*dev_),
            [this](gfx::TextureHandle h){dev_->destroyTexture(h);});
    }
    // Call only after full graphics device/queue idle (not after a compute
    // marker). The GPU callback state must already have been polled.
    bool drainRetiredAfterGpuIdle() {
        if(pending_)return false;
        if(dev_)retiredTextures_.drainAfterGpuIdle(
            [this](gfx::TextureHandle h){dev_->destroyTexture(h);});
        graphicsReaders_.afterGpuIdle();pagedGeometry_.afterGpuIdle();
        if(dev_)vsmShadowUpload_.collect(*dev_);
        return true;
    }

    bool ready() const{return dev_ && direct_.valid() && denoise_.valid();}
    bool pbrAvailable() const{return ready() && pbr_.valid() && pbrDenoise_.valid();}
    // Exact estimator shadow rays at 1 (every pixel, default) or 2 (one pixel per 2x2 block, rotating
    // with the frame seed). At 2 every light is still shaded per pixel; only the visibility of the
    // shadow-casting lights is shared, as a luminance-weighted ratio filtered by eye-distance agreement,
    // and pixels with no agreeing neighbour trace their own rays. About a quarter of the shadow rays.
    // Metal: the material (GGX) receiver path; Vulkan: both paths.
    void setExactShadowDownsample(uint32_t factor){exactShadowDownsample_=factor>=2u?2u:1u;}
    uint32_t exactShadowDownsample() const{return exactShadowDownsample_;}
    bool confirmedShaded() const{return historyValid_ && confirmedShaded_;}
    // An invalidated in-flight batch must not become confirmed when its
    // GPU fence arrives. Keep its ownership/fence, discard only history.
    void invalidateHistory()noexcept{
        historyValid_=false;ratioHistory_=false;pendingProducesHistory_=false;
    }
    bool busy() const{return bool(pending_);}
    uint64_t sourceRevision() const{return sourceRevision_;}
    uint64_t clusterGeneration() const{return sourcePacket_.clusterGeneration;}
    uint64_t geometryRevision() const{return geometryRevision_;}
    bool pagedGeometryActive()const noexcept{return pagedGeometryActive_;}
    bool ownsDevice(const gfx::Device& dev)const noexcept{return dev_==&dev;}
    bool gpuCasterGeometrySupported()const{return pbrAvailable()&&dev_&&giGpuClusterCasterBackendSupported(*dev_);}
    bool gpuCasterSourcesSupported(bool overrides,bool deformed)const{
        return gpuCasterGeometrySupported()&&(!overrides||modelVertexOverrideBackendSupported(*dev_))&&
               (!deformed||giGpuDeformedCasterBackendSupported(*dev_));
    }
    bool gpuCasterGeometryActive()const noexcept{return gpuCasterStamp_.valid();}
    bool alphaGeometryActive()const noexcept{return alphaStamp_.valid();}
    bool reliefGeometryActive()const noexcept{return alphaGeometryActive()&&reliefGeometry_;}
    bool terrainReliefGeometryActive()const noexcept{return reliefGeometryActive()&&terrainReliefGeometry_;}
    bool geometryCurrentForScene(uint64_t sceneToken)const {
        if(alphaGeometryActive()&&(!dev_||!pagedGeometryActive_||
           pagedGeometry_.gpuRefitActive()!=gpuCasterGeometryActive()||
           !alphaStamp_.matches(dev_->frameSerial(),dev_->gpuSubmissionFence(),sceneToken,geometryRevision_)))return false;
        return !gpuCasterGeometryActive()||(dev_&&pagedGeometryActive_&&pagedGeometry_.gpuRefitActive()&&
            pagedGeometry_.status().valid()&&gpuCasterStamp_.matches(dev_->frameSerial(),
                dev_->gpuSubmissionFence(),sceneToken,geometryRevision_));
    }
    const LumaWeavePagedGeometryUpload::Stats& pagedGeometryUploadStats()const noexcept{return pagedGeometry_.stats();}
    size_t sourceCount() const{return sourcePacket_.lights.size();}
    // The bounded cluster grid encloses every source's reach: nothing outside it is lit.
    bool gridBounds(float3& mn,float3& mx) const {
        const auto& g=sourcePacket_.uniforms;
        if(!sourcesReady_ || g.cellSize.w<.5f || !g.dims[0] || !g.dims[1] || !g.dims[2])return false;
        mn={g.origin.x,g.origin.y,g.origin.z};
        mx={g.origin.x+g.cellSize.x*float(g.dims[0]),g.origin.y+g.cellSize.y*float(g.dims[1]),
            g.origin.z+g.cellSize.z*float(g.dims[2])};
        return true;
    }
    // Most candidates / shadow casters one receiver can evaluate: the worst
    // cluster when the grid is bounded (encloses every source), else all.
    size_t worstCandidates() const{return worstCandidates_;}
    size_t worstShadowCasters() const{return worstShadowCasters_;}
    uint32_t width() const{return width_;}
    uint32_t height() const{return height_;}
    const LumaScreenSettings& settings() const{return settings_;}

    // No buffer release/reallocation while an old GPU command can read it.
    // Same-submission immutable transport. A previous compute may still
    // be pending: the upload owner retains separate fenced buffers.
    void revokeVirtualShadowPacket(){
        vsmShadowUpload_.revoke();
        if(dev_)vsmShadowUpload_.collect(*dev_);
    }
    void setVirtualShadowDiagnostics(bool enabled){vsmDiagnostics_=enabled;}
    const LumaVsmCounterReport& virtualShadowCounters()const{return vsmCounters_.latest();}
    uint64_t droppedVirtualShadowCounterReadbacks()const{return vsmCounters_.dropped();}
    bool stageVirtualShadowPacket(const LumaVsmGpuPacket& packet){
        revokeVirtualShadowPacket();
        if(!ready()||!sourcesReady_||!geometryReady_)return false;
        if(!vsmShadowUpload_.publish(*dev_,packet,sourcePacket_,geometryRevision_,vulkan_,vsmDiagnostics_))return false;
        // An older ray or map result must not be composed while this view
        // waits for a new direct dispatch (including busy/resize refusal).
        invalidateHistory();return true;
    }
    LumaVsmGpuBinding virtualShadowBinding()const{
        if(!ready()||!sourcesReady_||!geometryReady_)return {};
        return vsmShadowUpload_.bindingForFrame(*dev_,sourceRevision_,sourcePacket_.clusterGeneration,geometryRevision_);
    }
    bool setSources(const LumaGpuInputPacket& packet) {
        if(!ready()||busy()||!dev_->canUpdateSharedBuffers()||
           packet.lights.size()>LumaWeaveRegistry::kMaxSources ||
           packet.cells.empty()||packet.cells.size()>LumaWeaveClusters::kMaxCells ||
           packet.candidateIndices.size()>(1u<<20))return false;
        const auto& g=packet.uniforms;
        if(g.limits[0]!=packet.lights.size() ||
           g.limits[1]!=packet.candidateIndices.size() ||
           uint64_t(g.dims[0])*g.dims[1]*g.dims[2]!=packet.cells.size() ||
           g.cellSize.x<=0||g.cellSize.y<=0||g.cellSize.z<=0 ||
           !finite3({g.origin.x,g.origin.y,g.origin.z}) ||
           !finite3({g.cellSize.x,g.cellSize.y,g.cellSize.z}))
            return false;
        for(const auto& cell:packet.cells)
            if(size_t(cell.first)+cell.count>packet.candidateIndices.size())
                return false;
        for(auto index:packet.candidateIndices)
            if(index>=packet.lights.size())return false;
        LumaGpuInputPacket staged=packet;  // allocate before touching GPU handles
        auto lights=allocate(std::max<size_t>(1,packet.lights.size())*
                             sizeof(LumaGpuLight),
                             packet.lights.empty()?nullptr:packet.lights.data());
        if(!lights.valid())return false;
        // Vulkan has four buffer bindings: candidates follow the cells there.
        std::vector<uint8_t> packed;
        if(vulkan_) {
            const size_t cellBytes=packet.cells.size()*sizeof(LumaGpuClusterEntry);
            const size_t refBytes=packet.candidateIndices.size()*sizeof(uint32_t);
            packed.assign(cellBytes+(refBytes+15)/16*16,0);
            std::memcpy(packed.data(),packet.cells.data(),cellBytes);
            if(refBytes)std::memcpy(packed.data()+cellBytes,packet.candidateIndices.data(),refBytes);
        }
        auto cells=vulkan_?allocate(packed.size(),packed.data()):
            allocate(std::max<size_t>(1,packet.cells.size())*
                     sizeof(LumaGpuClusterEntry),packet.cells.data());
        if(!cells.valid()){dev_->destroyBuffer(lights);return false;}
        auto indices=allocate(std::max<size_t>(1,packet.candidateIndices.size())*
                              sizeof(uint32_t),
                              packet.candidateIndices.empty()?nullptr:packet.candidateIndices.data());
        if(!indices.valid()){
            dev_->destroyBuffer(lights);dev_->destroyBuffer(cells);return false;
        }
        dev_->destroyBuffer(lightBuffer_);dev_->destroyBuffer(clusterBuffer_);
        dev_->destroyBuffer(indexBuffer_);
        lightBuffer_=lights;clusterBuffer_=cells;indexBuffer_=indices;
        vsmShadowUpload_.revoke();
        sourcePacket_=std::move(staged);
        {
            const bool bounded=sourcePacket_.uniforms.cellSize.w>.5f;
            size_t casters=0;
            for(const auto& l:sourcePacket_.lights)casters+=l.settings.z>.5f;
            size_t worst=bounded?0:sourcePacket_.lights.size();
            if(bounded)for(const auto& cell:sourcePacket_.cells)
                worst=std::max<size_t>(worst,(cell.flags&1u)?sourcePacket_.lights.size():cell.count);
            worstCandidates_=worst;worstShadowCasters_=std::min(worst,casters);
        }
        sourceRevision_=packet.sourceRevision;
        sourcesReady_=true;
        historyValid_=false; // source identity/energy may have changed
        return true;
    }

    bool setGeometry(const GiGpuBvh& bvh,uint64_t revision,
                     size_t maxTriangles=GiGpuBvh::kMaxTriangles) {
        if(!revision || !giValidateGpuBvh(bvh,maxTriangles).valid ||
           !ready()||busy()||!dev_->gpuHealthy()||!dev_->canUpdateSharedBuffers())
            return false;
        if((gpuCasterGeometryActive()||alphaGeometryActive())&&revision<=geometryRevision_)return false;
        if(geometryReady_ && revision==geometryRevision_)return true;
        // Only the explicitly expanded packet takes the sparse path.
        // Legacy standalone callers retain the original flat upload API.
        if(maxTriangles>GiGpuBvh::kMaxTriangles){
            if(!pagedGeometry_.publish(*dev_,bvh))return false;
            pagedGeometryActive_=true;gpuCasterStamp_={};alphaStamp_={};reliefGeometry_=false;terrainReliefGeometry_=false;
            nodeCount_=uint32_t(bvh.nodes.size());
            geometryRevision_=revision;geometryReady_=true;historyValid_=false;
            return true;
        }
        auto tri=allocate(std::max<size_t>(1,bvh.triangles.size())*
                          sizeof(GiGpuBvhTri),
                          bvh.triangles.empty()?nullptr:bvh.triangles.data());
        if(!tri.valid())return false;
        auto nodes=allocate(std::max<size_t>(1,bvh.nodes.size())*
                            sizeof(GiGpuBvhNode),
                            bvh.nodes.empty()?nullptr:bvh.nodes.data());
        if(!nodes.valid()){dev_->destroyBuffer(tri);return false;}
        dev_->destroyBuffer(triangleBuffer_);dev_->destroyBuffer(nodeBuffer_);
        triangleBuffer_=tri;nodeBuffer_=nodes;pagedGeometryActive_=false;gpuCasterStamp_={};alphaStamp_={};reliefGeometry_=false;terrainReliefGeometry_=false;
        nodeCount_=uint32_t(bvh.nodes.size());
        geometryRevision_=revision;geometryReady_=true;historyValid_=false;
        return true;
    }

    // The producer owns the only two paged slots and the actual kernels.
    // Source resources are borrowed from the current real ModelDraw barrier;
    // the host freezes them until the same submission finishes. No readback
    // of vertex/index data or acceptance of a caller-forged encoded receipt.
    bool setGpuCasterGeometry(std::span<const GiGpuBvhTri> prefix,
            std::span<const GiGpuVertexCasterRange> ranges,uint64_t revision,uint64_t sceneToken,
            size_t maxTriangles=GiGpuBvh::kMaxPagedTriangles,
            std::span<const GiGpuClusterCasterBatch> clusters={},
            std::span<const GiGpuDeformedCasterBatch> deformed={},const LumaGpuAlphaFixedTail* alpha=nullptr) {
        return setGpuCasterGeometryImpl(prefix,ranges,revision,sceneToken,maxTriangles,clusters,deformed,
                                        alpha,{},{},{});
    }

    // Explicit ALR2 fixed CPU prefix + ordinary GPU-owned geometry.
    // The encoder never attaches relief to unknown GPU-generated vertices.
    // All borrowed receipt/material data remains synchronous.
    bool setGpuReliefCasterGeometry(std::span<const GiGpuBvhTri> prefix,
            std::span<const GiCpuAlphaTriangle> prefixCoverage,
            std::span<const std::shared_ptr<const GiCpuAlphaImage>> images,
            std::span<const LumaGpuReliefBinding> bindings,
            std::span<const GiGpuVertexCasterRange> ranges,uint64_t revision,uint64_t sceneToken,
            size_t maxTriangles=GiGpuBvh::kMaxPagedTriangles,
            std::span<const GiGpuClusterCasterBatch> clusters={},
            std::span<const GiGpuDeformedCasterBatch> deformed={}){
        if(bindings.empty()||prefixCoverage.size()!=prefix.size())return false;
        return setGpuCasterGeometryImpl(prefix,ranges,revision,sceneToken,maxTriangles,clusters,deformed,
                                        nullptr,prefixCoverage,images,bindings);
    }

    // ALR3 native candidates are built once from the exact selected
    // terrain owner and scene roster, within this same checked barrier.
    bool setTerrainReliefGeometry(const LumaGpuTerrainReliefNativePacket& terrain,
            uint64_t revision,uint64_t sceneToken,size_t maxTriangles=GiGpuBvh::kMaxPagedTriangles,
            std::span<const GiGpuVertexCasterRange> ranges={},
            std::span<const GiGpuClusterCasterBatch> clusters={},
            std::span<const GiGpuDeformedCasterBatch> deformed={}){
        if(!pbrAvailable()||busy()||!dev_->gpuHealthy()||!dev_->canUpdateSharedBuffers()||
           !revision||!sceneToken||!maxTriangles||maxTriangles>GiGpuBvh::kMaxPagedTriangles||
           terrain.triangleCount()>maxTriangles||(geometryReady_&&revision<=geometryRevision_)||
           !terrain.current(*dev_,sceneToken,revision))return false;
        const bool gpu=!ranges.empty()||!clusters.empty()||!deformed.empty();
        if(gpu!=terrain.fixed())return false;
        if(gpu)return setGpuCasterGeometryImpl(terrain.triangles(),ranges,revision,sceneToken,maxTriangles,
            clusters,deformed,nullptr,{},{},{},&terrain);
        const GiGpuCasterFrameStamp stamp{dev_->frameSerial(),dev_->gpuSubmissionFence(),sceneToken,revision};
        if(!stamp.valid()||terrain.logicalNodes()==0)return false;
        try{
            if(!ensureTerrainReliefPipeline(false)||
               !pagedGeometry_.publishTerrainRelief(*dev_,terrain,sceneToken,revision))return false;
            alphaStamp_=stamp;gpuCasterStamp_={};reliefGeometry_=terrainReliefGeometry_=true;
            pagedGeometryActive_=true;geometryReady_=true;geometryRevision_=revision;
            nodeCount_=uint32_t(terrain.logicalNodes());invalidateHistory();return true;
        }catch(const std::exception&){return false;}
    }

private:
    bool setGpuCasterGeometryImpl(std::span<const GiGpuBvhTri> prefix,
            std::span<const GiGpuVertexCasterRange> ranges,uint64_t revision,uint64_t sceneToken,
            size_t maxTriangles,std::span<const GiGpuClusterCasterBatch> clusters,
            std::span<const GiGpuDeformedCasterBatch> deformed,const LumaGpuAlphaFixedTail* alpha,
            std::span<const GiCpuAlphaTriangle> prefixCoverage,
            std::span<const std::shared_ptr<const GiCpuAlphaImage>> images,
            std::span<const LumaGpuReliefBinding> bindings,
            const LumaGpuTerrainReliefNativePacket* terrain=nullptr){
        const bool relief=!bindings.empty();
        if(unsigned(bool(alpha))+unsigned(relief)+unsigned(bool(terrain))>1u||!gpuCasterSourcesSupported(!ranges.empty(),!deformed.empty())||busy()||!dev_->gpuHealthy()||
           !dev_->canUpdateSharedBuffers()||!revision||!sceneToken||
           (geometryReady_&&revision<=geometryRevision_)||
           (ranges.empty()&&clusters.empty()&&deformed.empty()))return false;
        const GiGpuCasterFrameStamp stamp{dev_->frameSerial(),dev_->gpuSubmissionFence(),sceneToken,revision};
        if(!stamp.valid())return false;
        size_t count=0;
        if(!giGpuCasterTriangleCount(prefix.size(),ranges,clusters,maxTriangles,count,deformed))return false;
        if(alpha&&(!alpha->matchesPrefix(prefix)||alpha->triangleCount()!=count||alpha->nodes().empty()))return false;
        if(terrain&&(!terrain->fixed()||!terrain->matchesPrefix(prefix)||terrain->triangleCount()!=count||
                     !terrain->current(*dev_,sceneToken,revision)))return false;
        if(!giGpuMixedCasterSourcesCurrent(*dev_,prefix,ranges,clusters,deformed,sceneToken,revision))return false;
        GiGpuCasterRefitTopology topology;
        if(!makeGiGpuCasterRefitTopology(count,topology)||!ensureGpuCasterPipelines()||
           (!clusters.empty()&&!ensureClusterCasterPipelines())||
           (alpha&&!ensureAlphaCasterPipeline())||
           (relief&&!ensureReliefCasterPipeline())||(terrain&&!ensureTerrainReliefPipeline(true)))return false;
        // Rebuild from current receipts only after pipeline and topology
        // admission. No caller-supplied stale ALR2 tail can be published.
        std::optional<LumaGpuReliefFixedTail> fixedRelief;
        if(relief){
            try{
                fixedRelief=LumaGpuReliefPacket::buildFixed(*dev_,prefixCoverage,images,count,prefix,
                                                            bindings,sceneToken,revision);
                if(!fixedRelief)return false;
            }catch(const std::exception&){return false;}
        }
        const size_t extra=terrain?terrain->nodes().size():relief?fixedRelief->nodes().size():alpha?alpha->nodes().size():0;
        GiGpuCasterStatusTail tail{topology.nodes.size(),0};
        if(vulkan_&&!giGpuCasterStatusTail(topology.nodes.size(),sizeof(GiGpuBvhNode),
                                         offsetof(GiGpuBvhNode,meta),tail))return false;
        if(!pagedGeometry_.publishGpuRefit(*dev_,count,tail.physicalNodes,
                [&](gfx::BufferHandle tri,gfx::BufferHandle nodes,gfx::BufferHandle status){
                    // The owner thread keeps these bindings frozen, but
                    // recheck live revisions after inactive-slot allocation
                    // as well, before any candidate writes or dispatches.
                    for(const auto& binding:bindings)
                        if(!binding.model||!binding.material||!binding.receipt||
                           !binding.receipt->current(*dev_,*binding.model,*binding.material))return false;
                    if(terrain&&!terrain->current(*dev_,sceneToken,revision))return false;
                    GiGpuCasterCandidateReceipt receipt;
                    return encodeGiGpuMixedCasterCandidate(*dev_,
                        {casterExpand_,casterRefit_,clusterCasterScan_,clusterCasterExpand_},
                        prefix,ranges,clusters,sceneToken,revision,{tri,nodes,status},receipt,maxTriangles,deformed,alpha,
                        fixedRelief?&*fixedRelief:nullptr,terrain)&&
                        receipt.encoded&&receipt.triangles==count&&receipt.nodes==topology.nodes.size()&&
                        stamp.matches(receipt.frameSerial,receipt.fence,receipt.sceneToken,receipt.geometryRevision)&&
                        receipt.buffers.triangles==tri&&receipt.buffers.nodes==nodes&&receipt.buffers.status==status;
                },extra))return false;
        gpuCasterStamp_=stamp;alphaStamp_=(alpha||relief||terrain)?stamp:GiGpuCasterFrameStamp{};
        reliefGeometry_=relief||terrain;terrainReliefGeometry_=bool(terrain);
        pagedGeometryActive_=true;geometryReady_=true;
        geometryRevision_=revision;nodeCount_=uint32_t(topology.nodes.size());
        invalidateHistory();return true;
    }

public:
    // Explicit same-view CPU-authored alpha geometry. The host certifies
    // completeness/lifetime at the checked view barrier; no ordinary fallback.
    bool setAlphaGeometry(const GiCpuAlphaVisibility& snapshot,uint64_t revision,uint64_t sceneToken){
        if(!pbrAvailable()||busy()||!dev_->gpuHealthy()||!dev_->canUpdateSharedBuffers()||
           !revision||!sceneToken||(geometryReady_&&revision<=geometryRevision_))return false;
        const GiGpuCasterFrameStamp stamp{dev_->frameSerial(),dev_->gpuSubmissionFence(),sceneToken,revision};
        if(!stamp.valid())return false;
        try{
            auto packet=LumaGpuAlphaPacket::build(snapshot);
            if(!packet)return false;
            if(!pbrAlpha_.valid())pbrAlpha_=dev_->createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA,
                luma_vk::kDirectPbrAlpha,"Luma UV-aware checked direct GGX"});
            const auto nodes=uint32_t(packet->logicalNodes());
            if(!pbrAlpha_.valid()||!pagedGeometry_.publishAlpha(*dev_,std::move(*packet)))return false;
            alphaStamp_=stamp;gpuCasterStamp_={};reliefGeometry_=false;terrainReliefGeometry_=false;pagedGeometryActive_=true;geometryReady_=true;
            geometryRevision_=revision;nodeCount_=nodes;
            invalidateHistory();return true;
        }catch(const std::exception&){return false;}
    }

    // Explicit sorted CPU ALR2 only. Build from the current borrowed
    // receipts in this very call, not from a previously staged packet.
    // Share the existing alpha same-view stamp and no-history policy.
    bool setReliefGeometry(const GiCpuAlphaVisibility& snapshot,
            std::span<const LumaGpuReliefBinding> bindings,uint64_t revision,uint64_t sceneToken){
        if(!pbrAvailable()||busy()||
           (dev_->info().backend!=gfx::Backend::Metal&&dev_->info().backend!=gfx::Backend::Vulkan)||
           !dev_->gpuHealthy()||!dev_->canUpdateSharedBuffers()||!revision||!sceneToken||
           (geometryReady_&&revision<=geometryRevision_))return false;
        const GiGpuCasterFrameStamp stamp{dev_->frameSerial(),dev_->gpuSubmissionFence(),sceneToken,revision};
        if(!stamp.valid())return false;
        try{
            if(!pbrRelief_.valid())pbrRelief_=dev_->createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF,
                luma_vk::kDirectPbrRelief,"Luma ALR2 checked direct GGX"});
            if(!pbrRelief_.valid())return false;
            auto packet=LumaGpuReliefPacket::build(*dev_,snapshot,bindings);
            if(!packet)return false;
            const auto nodes=uint32_t(packet->logicalNodes());
            if(!pagedGeometry_.publishRelief(*dev_,std::move(*packet)))return false;
            alphaStamp_=stamp;gpuCasterStamp_={};reliefGeometry_=true;terrainReliefGeometry_=false;
            pagedGeometryActive_=true;geometryReady_=true;
            geometryRevision_=revision;nodeCount_=nodes;
            invalidateHistory();return true;
        }catch(const std::exception&){return false;}
    }

    bool resize(uint32_t w,uint32_t h) {
        collectRetiredTextures();
        if(!ready()||busy()||!dev_->canUpdateSharedBuffers() ||
           !w||!h||uint64_t(w)*h>settings_.maxPixels ||
           uint64_t(w)*h>kAbsolutePixelCap)
            return false;
        if(width_==w&&height_==h&&raw_.valid())return true;
        const size_t previousCount=size_t(raw_.valid())+
            size_t(filtered_[0].valid())+size_t(filtered_[1].valid())+
            size_t(normalDepth_[0].valid())+size_t(normalDepth_[1].valid())+size_t(ratio_[0].valid())+size_t(ratio_[1].valid());
        // If the old RHI has no GPU fence, fail closed at the bounded
        // quarantine limit rather than destroying images still sampled by
        // a prior HDR composite or growing VRAM without limit.
        if(!retiredTextures_.prepare(previousCount))return false;
        std::array<gfx::TextureHandle,5> created{};
        std::vector<uint16_t> zeroes(size_t(w)*h*4u,0);
        gfx::TextureDesc d;
        d.width=int(w);d.height=int(h);
        d.format=gfx::PixelFormat::RGBA16F;
        d.filter=gfx::Filter::Nearest;d.storage=true;d.data=zeroes.data();
        d.label="LumaWeave direct/temporal history";
        for(auto& t:created) {
            t=dev_->createTexture(d);
            if(!t.valid()) {
                for(auto h:created)if(h.valid())dev_->destroyTexture(h);
                return false;
            }
        }
        gfx::TextureDesc rd=d;
        rd.width=int((w+1u)/2u);rd.height=int((h+1u)/2u);rd.data=nullptr;
        rd.label="LumaWeave Exact half-resolution shadow ratio";
        const auto ratio=dev_->createTexture(rd),ratioOld=dev_->createTexture(rd);
        if(!ratio.valid() || !ratioOld.valid()) {
            for(auto h:created)if(h.valid())dev_->destroyTexture(h);
            if(ratio.valid())dev_->destroyTexture(ratio);
            if(ratioOld.valid())dev_->destroyTexture(ratioOld);
            return false;
        }
        const uint64_t fence=lumaWeaveSubmittedFence(*dev_);
        retiredTextures_.retire(raw_,fence);
        retiredTextures_.retire(ratio_[0],fence);
        retiredTextures_.retire(ratio_[1],fence);
        ratio_[0]=ratio;ratio_[1]=ratioOld;ratioIndex_=0;ratioHistory_=false;
        for(auto& t:filtered_)retiredTextures_.retire(t,fence);
        for(auto& t:normalDepth_)retiredTextures_.retire(t,fence);
        raw_=created[0];
        filtered_[0]=created[1];filtered_[1]=created[2];
        normalDepth_[0]=created[3];normalDepth_[1]=created[4];
        width_=w;height_=h;confirmedWidth_=confirmedHeight_=0;
        confirmedIndex_=0;historyValid_=false;
        confirmedShaded_=pendingShaded_=false;
        return true;
    }

    // Active Metal frame AFTER HDR scene pass has ended, BEFORE PostFx resolves.
    // Actual scene depth must be shader-readable, and matrices must use the
    // renderer's clip-depth and origin conventions (Metal zero-to-one NDC).
    Submission dispatch(gfx::TextureHandle sceneDepth,
                        uint32_t sceneWidth,uint32_t sceneHeight,
                        const mat4& inverseVP,const mat4& currentVP,
                        float3 eye,uint32_t samples,uint32_t frameSeed,
                        SurfaceInputs surface,
                        gfx::TextureHandle objectVelocity={},uint64_t checkedSceneToken=0) {
        Submission result;
        const bool gpuCaster=gpuCasterGeometryActive(),alpha=alphaGeometryActive(),relief=reliefGeometryActive();
        const auto checkedPipeline=terrainReliefGeometryActive()?(gpuCaster?pbrTerrainReliefCaster_:pbrTerrainRelief_):
            relief?(gpuCaster?pbrReliefCaster_:pbrRelief_):(gpuCaster?pbrAlphaCaster_:pbrAlpha_);
        if(!geometryCurrentForScene(checkedSceneToken)||
           (gpuCaster&&(!surface.complete()||!pbrCaster_.valid()))||
           (alpha&&(!surface.complete()||!checkedPipeline.valid())))return result;
        if(surface.any() && !surface.complete())return result;
        if(!ready()||busy()||!dev_->gpuHealthy()||!sourcesReady_||!geometryReady_||
           (pagedGeometryActive_&&(!pagedGeometry_.ready()||!dev_->gpuSubmissionFence()))||
           !raw_.valid()||!sceneDepth.valid()||!sceneWidth||!sceneHeight||
           !finite3(eye)||(samples<1&&!settings_.exact)||samples>settings_.maxSamples||
           !dev_->canUpdateSharedBuffers())return result;
        const uint64_t pixels=uint64_t(width_)*height_;
        const uint64_t sources=sourcePacket_.lights.size();
        const bool exact=samples==0;   // Exact estimator: see LumaScreenSettings::exact
        if(exact ? pixels*uint64_t(worstCandidates_)>settings_.maxCandidateEvaluations :
                   pixels*(uint64_t(samples)+1u)*sources>settings_.maxCandidateEvaluations)
            return result; // correctness-preserving admission failure
        // ALWAYS write the opposite ping-pong slot, even on the very first
        // frame or after invalidation. The denoiser binds oldFiltered as
        // texture(3), and Metal must never sample a texture while writing to
        // the same resource at texture(0), even if historyWeight is zero.
        const uint32_t dst=1u-confirmedIndex_;
        ScreenParams p;
        p.invVP=inverseVP;
        p.eye={eye.x,eye.y,eye.z,dev_->info().renderTargetFlipY?1.f:0.f};
        p.resolution={float(width_),float(height_),float(sceneWidth),float(sceneHeight)};
        p.grid=sourcePacket_.uniforms;
        p.grid.limits[2]=uint32_t(pixels);
        p.grid.limits[3]=samples;
        p.control={nodeCount_,frameSeed,width_,dev_->info().clipDepthZeroToOne?1u:0u};
        const bool shaded=surface.complete() && pbrAvailable();
        const auto vsm=virtualShadowBinding();
        const bool eligibleHybrid=!gpuCaster&&!alpha&&vsm.valid()&&(!vulkan_||vsm.wordBase);
        bool counted=eligibleHybrid&&vsm.counterWord!=0;
        auto hybridPipe=eligibleHybrid?ensureVirtualShadowPipeline(shaded,counted):gfx::ComputeHandle{};
        // Optional diagnostics must not remove the ordinary hybrid path.
        if(counted&&!hybridPipe.valid()){
            counted=false;hybridPipe=ensureVirtualShadowPipeline(shaded,false);
        }
        bool hybrid=hybridPipe.valid();
        if(hybrid){invalidateHistory();p.prevEye.x=float(vsm.wordBase);p.prevEye.y=float(vsm.counterWord);}
        // A diffuse history is not compatible with a newly material-reflected
        // GGX output, nor vice versa. Never reproject across mode switches.
        if(gpuCaster||alpha||(historyValid_ && confirmedShaded_!=shaded))historyValid_=false;
        if((gpuCaster||alpha)&&!shaded)return result; // never substitute alpha-blind diffuse
        const auto triangles=pagedGeometryActive_?pagedGeometry_.triangles():triangleBuffer_;
        const auto nodes=pagedGeometryActive_?pagedGeometry_.nodes():nodeBuffer_;
        if(pagedGeometryActive_)pagedGeometry_.markRead(*dev_);
        // limits.y is free in the screen kernels: the Exact shadow mode (0 per pixel, 1 ratio pass, 2 split).
        const bool splitShadows=exact && !hybrid && !gpuCaster && !alpha && exactShadowDownsample_==2u && nodeCount_>0u &&
                                worstShadowCasters_>0u && ratio_[0].valid() && ratio_[1].valid() && (shaded || vulkan_);
        p.grid.limits[1]=splitShadows?2u:0u;
        auto encodeDirect=[&](const ScreenParams& params,gfx::TextureHandle out,gfx::TextureHandle ratioIn,
                              uint32_t count)->bool {
            if(!dev_->beginCompute(hybrid?hybridPipe:alpha?checkedPipeline:gpuCaster?pbrCaster_:shaded?pbr_:direct_))return false;
            bool encoded=false;
            dev_->setComputeUniforms(&params,sizeof(params));
            if(vulkan_) {
                // Storage image 0; sampled 0.. = bindings 4..; buffers 0..3 = 12..15.
                dev_->setComputeBuffer(0,lightBuffer_);
                dev_->setComputeBuffer(1,hybrid?vsm.sidecar:clusterBuffer_);
                dev_->setComputeBuffer(2,triangles);
                dev_->setComputeBuffer(3,nodes);
                dev_->setComputeTexture(0,sceneDepth);
                if(shaded) {
                    dev_->setComputeTexture(1,surface.material);
                    dev_->setComputeTexture(2,surface.normalRoughness);
                    dev_->setComputeTexture(3,surface.depth);
                }
                dev_->setComputeTexture(4,ratioIn);
                if(hybrid){dev_->setComputeTexture(5,vsm.atlas);dev_->setComputeTexture(6,vsm.table);}
                encoded=dev_->bindComputeStorageTexture(0,out) && dev_->dispatchChecked(count);
            } else {
                dev_->setComputeBuffer(0,lightBuffer_);
                dev_->setComputeBuffer(1,clusterBuffer_);
                dev_->setComputeBuffer(2,indexBuffer_);
                dev_->setComputeBuffer(3,triangles);
                dev_->setComputeBuffer(4,nodes);
                if(gpuCaster)dev_->setComputeBuffer(5,pagedGeometry_.status());
                if(hybrid){dev_->setComputeBuffer(6,vsm.sidecar);dev_->setComputeTexture(6,vsm.atlas);dev_->setComputeTexture(7,vsm.table);}
                dev_->setComputeTexture(0,out);
                dev_->setComputeTexture(1,sceneDepth);
                if(shaded) {
                    dev_->setComputeTexture(2,surface.material);
                    dev_->setComputeTexture(3,surface.normalRoughness);
                    dev_->setComputeTexture(4,surface.depth);
                    dev_->setComputeTexture(5,ratioIn);
                }
                dev_->dispatch(count);
                encoded=dev_->computeDispatchSucceeded();
            }
            dev_->endCompute();
            return encoded;
        };
        bool directEncoded=true;
        uint32_t ratioRead=ratioIndex_;
        if(splitShadows) {
            // Visibility of one pixel per 2x2 block, blended with the previous ratio pass reprojected
            // (ping-pong; the previous one is bound where the full pass later reads the new one).
            ScreenParams half=p;
            const uint32_t hw=(width_+1u)/2u,hh=(height_+1u)/2u;
            const uint32_t next=1u-ratioIndex_;
            const bool history=ratioHistory_ && length(eye-ratioEye_)<=settings_.cameraCutMetres;
            half.grid.limits[1]=1u;
            half.grid.limits[2]=hw*hh;
            half.control[2]=hw;
            half.prevVP=ratioVP_;
            half.prevEye={ratioEye_.x,ratioEye_.y,ratioEye_.z,history?1.f:0.f};
            directEncoded=encodeDirect(half,ratio_[next],ratio_[ratioIndex_],hw*hh);
            if(directEncoded) {
                ratioIndex_=ratioRead=next;ratioHistory_=true;ratioVP_=currentVP;ratioEye_=eye;
            } else ratioHistory_=false;
        } else ratioHistory_=false;
        directEncoded=directEncoded && encodeDirect(p,raw_,ratio_[ratioRead].valid()?ratio_[ratioRead]:raw_,uint32_t(pixels));
        // Counter instrumentation is optional: if its encoder refuses,
        // retry the uninstrumented hybrid variant first. Never publish
        // counters from a partially encoded diagnostic attempt.
        if(!directEncoded&&hybrid&&counted&&dev_->gpuHealthy()){
            counted=false;hybridPipe=ensureVirtualShadowPipeline(shaded,false);
            if(hybridPipe.valid())
                directEncoded=encodeDirect(p,raw_,ratio_[ratioRead].valid()?ratio_[ratioRead]:raw_,uint32_t(pixels));
        }
        // If a native hybrid encoder refuses the optional resources,
        // retry the ordinary full direct path while the device is healthy.
        // The second ordered dispatch overwrites every logical output pixel;
        // never reuse a partial hybrid image or enable shadow-ratio history.
        if(!directEncoded&&hybrid&&dev_->gpuHealthy()){
            hybrid=false;p.prevEye={};p.grid.limits[1]=0;
            directEncoded=encodeDirect(p,raw_,ratio_[ratioRead].valid()?ratio_[ratioRead]:raw_,uint32_t(pixels));
        }

        if(!directEncoded) { queueFence(currentVP,eye,confirmedIndex_,false);return result; }
        DenoiseParams denoise;
        denoise.current=p;
        denoise.prevVP=previousVP_;
        bool historic=!hybrid && !gpuCaster && !alpha && !exact && historyValid_ && length(eye-previousEye_)<=settings_.cameraCutMetres;
        denoise.history={historic?1.f:0.f,settings_.maxHistoryWeight,
                         settings_.normalAgreement,settings_.depthThreshold};
        // Optional PRISMA object velocity (signed RG, B = object mask) for
        // the history of moving objects; camera reprojection elsewhere.
        denoise.spatial={settings_.spatialDepthTolerance,settings_.historyColorClamp,
                         exact?-1.f:settings_.cameraCutMetres,objectVelocity.valid()?1.f:0.f};
        const gfx::TextureHandle velocityInput=objectVelocity.valid()?objectVelocity:raw_;
        if(!dev_->beginCompute(shaded?pbrDenoise_:denoise_)) {
            // The DIRECT encoder was already submitted. Even on denoiser
            // failure, fence its raw input/output before another dispatch or
            // source reallocation. Do not mark an unfinished image renderable.
            queueFence(currentVP,eye,confirmedIndex_,false);
            return result;
        }
        bool denoiseEncoded=false;
        dev_->setComputeUniforms(&denoise,sizeof(denoise));
        if(vulkan_) {
            dev_->setComputeTexture(0,raw_);
            dev_->setComputeTexture(1,filtered_[confirmedIndex_]);
            dev_->setComputeTexture(2,normalDepth_[confirmedIndex_]);
            dev_->setComputeTexture(3,sceneDepth);
            if(shaded)dev_->setComputeTexture(4,surface.normalRoughness);
            dev_->setComputeTexture(5,velocityInput);
            denoiseEncoded=dev_->bindComputeStorageTexture(0,filtered_[dst]) &&
                           dev_->bindComputeStorageTexture(1,normalDepth_[dst]) &&
                           dev_->dispatchChecked(uint32_t(pixels));
        } else {
            dev_->setComputeTexture(0,filtered_[dst]);
            dev_->setComputeTexture(1,normalDepth_[dst]);
            dev_->setComputeTexture(2,raw_);
            dev_->setComputeTexture(3,filtered_[confirmedIndex_]);
            dev_->setComputeTexture(4,normalDepth_[confirmedIndex_]);
            dev_->setComputeTexture(5,sceneDepth);
            if(shaded)dev_->setComputeTexture(6,surface.normalRoughness);
            dev_->setComputeTexture(7,velocityInput);
            dev_->dispatch(uint32_t(pixels));
            denoiseEncoded=dev_->computeDispatchSucceeded();
        }
        dev_->endCompute();
        if(!denoiseEncoded) { queueFence(currentVP,eye,confirmedIndex_,false);return result; }

        const bool async=queueFence(currentVP,eye,dst,true,hybrid);
        pendingShaded_=shaded;
        result={true,async,pendingSerial_,sourceRevision_,geometryRevision_,
                width_,height_,samples,exact?pixels*worstShadowCasters_:pixels*samples,
                exact?pixels*worstCandidates_:pixels*(uint64_t(samples)+1u)*sources,shaded,
                gpuCaster,gpuCaster&&pending_&&pending_->casterReadQueued};
        result.virtualShadows=hybrid;
        if(hybrid&&counted)result.shadowCountersQueued=vsmCounters_.queue(*dev_,vsm,result.serial,
            exact?pixels*worstCandidates_:pixels*samples);
        return result;
    }

    // No other command may modify the scene's render targets between the
    // compute kernel and this callback's command-buffer fence.
    // Same-current-frame compositing ONLY: called immediately after dispatch
    // by the PostProcess wrapper, before ending/submitting the command buffer.
    // GPU encoder order guarantees visibility even before the fence callback.
    gfx::TextureHandle encodedOutput(uint64_t serial) const {
        if(pending_&&pending_->gpuCaster&&!geometryCurrentForScene(gpuCasterStamp_.scene))return {};
        if(pending_&&pending_->alpha&&!geometryCurrentForScene(alphaStamp_.scene))return {};
        const auto texture=pending_ && pendingProducesHistory_ &&
            pendingSerial_==serial ? filtered_[pendingIndex_] :
            gfx::TextureHandle{};
        // Returning an owned GPU texture is a graphics-sampling borrow.
        // The last COMPUTE fence cannot authorize destroying this output.
        if(texture.valid() && dev_)
            graphicsReaders_.markUsed(lumaWeaveSubmittedFence(*dev_));
        return texture;
    }

    // This prior result is safe only for the exact prior camera/source revision.
    // Callers cannot blindly draw it on new frames of moving geometry.
    gfx::TextureHandle confirmedOutput() const {
        // The pending producer targets the OTHER ping-pong slot. The last
        // completed history remains immutable/readable until this next fence.
        const auto texture=ready() && historyValid_ ?
            filtered_[confirmedIndex_] : gfx::TextureHandle{};
        if(texture.valid() && dev_)
            graphicsReaders_.markUsed(lumaWeaveSubmittedFence(*dev_));
        return texture;
    }
    bool canReuseConfirmedFor(const mat4& vp,float3 camera) const {
        // Query only: do not register a graphics borrow until the caller
        // actually requests confirmedOutput() for a draw.
        if(!(ready() && historyValid_ && filtered_[confirmedIndex_].valid()) ||
           !finite3(camera) ||
           length(camera-previousEye_)>1e-4f)return false;
        for(int i=0;i<16;++i)
            if(std::abs(vp.m[i]-previousVP_.m[i])>1e-5f)return false;
        return true;
    }

    // Required only when asynchronous RHI readback rejected an encoded batch.
    // The host MUST have a genuine independent GPU completion fence.
    bool confirmExternalCompletion(uint64_t serial,bool success) {
        if(!pending_ || pendingSerial_!=serial || pending_->async || pending_->gpuCaster)return false;
        pending_->success.store(success,std::memory_order_release);
        pending_->ready.store(true,std::memory_order_release);
        return true;
    }

    Completion poll() {
        Completion result;
        if(dev_)vsmCounters_.collect(*dev_);
        // Queue-ordered backend (Metal): a submitted dispatch is complete for every LATER GPU command (same
        // queue, hazard tracked), so it becomes the confirmed history now instead of when the CPU sees its
        // fence. Without this the host waited for the GPU every frame with moving lights (CPU/GPU serialized).
        // Only after its own frame was submitted (pendingFence_ < next fence), never within that frame.
        const bool queueDone=queueOrdered_ && pending_ && pendingFence_ && dev_->gpuSubmissionFence()>pendingFence_;
        if(pending_ && pendingFence_ && ((queueDone&&!pending_->gpuCaster)||dev_->gpuCompletedFence()>=pendingFence_) &&
           (!pending_->gpuCaster||!pending_->casterReadQueued)) {
            // A completed submission fence is not evidence that GPU caster
            // validation passed. If readback was refused, report unknown.
            pending_->success.store(!pending_->gpuCaster&&dev_->gpuHealthy(),std::memory_order_release);
            pending_->ready.store(true,std::memory_order_release);
        }
        if(!pending_ || !pending_->ready.load(std::memory_order_acquire))
            return result;
        result.completed=true;
        result.success=pending_->success.load(std::memory_order_acquire);
        result.serial=pendingSerial_;
        result.gpuCasterStatusGated=pending_->gpuCaster;
        result.gpuCasterStatusKnown=pending_->casterStatusKnown;
        result.gpuCasterStatus=pending_->casterStatus;
        if(result.success && pendingProducesHistory_ && !pending_->gpuCaster&&!pending_->alpha&&!pending_->virtualShadows) {
            confirmedIndex_=pendingIndex_;
            previousVP_=pendingVP_;
            previousEye_=pendingEye_;
            confirmedWidth_=width_;confirmedHeight_=height_;
            historyValid_=true;
            confirmedShaded_=pendingShaded_;
        } else if(!result.success||pending_->gpuCaster||pending_->alpha||pending_->virtualShadows) {
            historyValid_=false;
        }
        pending_.reset();pendingFence_=0;
        pendingSerial_=0;
        pendingProducesHistory_=false;
        return result;
    }

private:
    gfx::ComputeHandle ensureVirtualShadowPipeline(bool shaded,bool diagnostics){
        const size_t i=(shaded?1:0)+(diagnostics?2:0);
        if(vsmAttempted_[i])return vsmDirect_[i];
        vsmAttempted_[i]=true;
        const auto m=luma_vsm_kernel::metal(shaded,diagnostics),g=luma_vsm_kernel::glsl(shaded,diagnostics);
        if(m.empty()||g.empty())return {};
        gfx::ComputeDesc desc;desc.msl=m.c_str();desc.glsl=g.c_str();
        desc.label=shaded?"Luma VSM hybrid GGX":"Luma VSM hybrid diffuse";
        vsmDirect_[i]=dev_->createCompute(desc);return vsmDirect_[i];
    }
    bool ensureTerrainReliefPipeline(bool status){
        auto& handle=status?pbrTerrainReliefCaster_:pbrTerrainRelief_;
        if(handle.valid())return true;
        if(!pbrAvailable()||(status&&!gpuCasterGeometrySupported()))return false;
        handle=dev_->createCompute({
            status?AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF_STATUS:AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF,
            status?luma_vk::kDirectPbrTerrainReliefStatus:luma_vk::kDirectPbrTerrainRelief,
            status?"Luma ALR3 status-gated direct GGX":"Luma ALR3 checked direct GGX"});
        return handle.valid();
    }
    bool ensureReliefCasterPipeline(){
        if(pbrReliefCaster_.valid())return true;
        if(!gpuCasterGeometrySupported())return false;
        pbrReliefCaster_=dev_->createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF_STATUS,
            luma_vk::kDirectPbrReliefStatus,"Luma ALR2 status-gated direct GGX"});
        return pbrReliefCaster_.valid();
    }
    bool ensureAlphaCasterPipeline(){
        if(pbrAlphaCaster_.valid())return true;
        if(!gpuCasterGeometrySupported())return false;
        pbrAlphaCaster_=dev_->createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA_STATUS,
            luma_vk::kDirectPbrAlphaStatus,"Luma UV-aware status-gated direct GGX"});
        return pbrAlphaCaster_.valid();
    }
    bool ensureGpuCasterPipelines(){
        if(casterExpand_.valid()&&casterRefit_.valid()&&pbrCaster_.valid())return true;
        if(!gpuCasterGeometrySupported())return false;
        const auto expand=dev_->createCompute({kGiGpuCasterExpandMsl,kGiGpuCasterExpandGlsl,
                                      "Luma GPU caster expansion",gfx::VulkanComputeLayout::BufferPushConstants});
        const auto refit=dev_->createCompute({kGiGpuCasterRefitMsl,kGiGpuCasterRefitGlsl,
                                            "Luma GPU caster refit",gfx::VulkanComputeLayout::BufferPushConstants});
        const auto pbr=dev_->createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_STATUS,luma_vk::kDirectPbrStatus,
                                            "Luma GPU status-gated direct GGX"});
        if(!expand.valid()||!refit.valid()||!pbr.valid()){
            for(auto h:{expand,refit,pbr})if(h.valid())dev_->destroyCompute(h);
            return false;
        }
        casterExpand_=expand;casterRefit_=refit;pbrCaster_=pbr;return true;
    }
    bool ensureClusterCasterPipelines(){
        if(clusterCasterScan_.valid()&&clusterCasterExpand_.valid())return true;
        if(!gpuCasterGeometrySupported())return false;
        const auto scan=dev_->createCompute({kGiGpuClusterCasterScanMsl,kGiGpuClusterCasterScanGlsl,
                                  "Luma GPU cluster caster scan",gfx::VulkanComputeLayout::BufferPushConstants});
        const auto expand=dev_->createCompute({kGiGpuClusterCasterExpandMsl,kGiGpuClusterCasterExpandGlsl,
                                  "Luma GPU cluster caster expansion",gfx::VulkanComputeLayout::BufferPushConstants});
        if(!scan.valid()||!expand.valid()){
            for(auto h:{scan,expand})if(h.valid())dev_->destroyCompute(h);
            return false;
        }
        clusterCasterScan_=scan;clusterCasterExpand_=expand;return true;
    }
    bool queueFence(const mat4& vp,float3 eye,uint32_t outputIndex,bool producedHistory,bool virtualShadows=false) {
        auto state=std::make_shared<Fence>();
        pendingFence_=dev_->gpuSubmissionFence();
        state->gpuCaster=gpuCasterGeometryActive();state->alpha=alphaGeometryActive();state->virtualShadows=virtualShadows;
        bool async=false;
        if(state->gpuCaster){
            // Diagnostic readback only, not a CPU dependency for same-frame
            // shading. The direct shader has already gated all ray reads.
            state->casterReadQueued=dev_->readBufferAsync(pagedGeometry_.status(),sizeof(uint32_t),
                [state,producedHistory](std::vector<uint8_t> bytes){
                    if(bytes.size()==sizeof(uint32_t)){
                        std::memcpy(&state->casterStatus,bytes.data(),sizeof(uint32_t));
                        state->casterStatusKnown=true;
                    }
                    state->success.store(producedHistory&&state->casterStatusKnown&&
                        giGpuCasterStatusAccepted(state->casterStatus),std::memory_order_release);
                    state->ready.store(true,std::memory_order_release);
                });
            async=state->casterReadQueued||pendingFence_;
        }else{
            async=pendingFence_ || dev_->readBufferAsync(marker_,sizeof(uint32_t),
                [state](std::vector<uint8_t> bytes) {
                    uint32_t marker=0;
                    if(bytes.size()==sizeof(marker))
                        std::memcpy(&marker,bytes.data(),sizeof(marker));
                    state->success.store(marker==kMarker,std::memory_order_release);
                    state->ready.store(true,std::memory_order_release);
                });
        }
        state->async=async;
        pending_=state;
        pendingSerial_=++serial_;
        pendingIndex_=outputIndex;
        pendingProducesHistory_=producedHistory;
        pendingVP_=vp;
        pendingEye_=eye;
        return async;
    }

    struct Fence {
        std::atomic<bool> ready{false};
        std::atomic<bool> success{false};
        bool async=false,gpuCaster=false,alpha=false,casterReadQueued=false,casterStatusKnown=false,virtualShadows=false;
        uint32_t casterStatus=0;
    };
    static bool finite3(float3 p) {
        return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
    }
    static bool validate(const LumaScreenSettings& s) {
        return s.maxPixels>=64&&s.maxPixels<=kAbsolutePixelCap &&
               s.maxSamples>=1&&s.maxSamples<=8 &&
               s.maxCandidateEvaluations>=64&&
               s.maxCandidateEvaluations<=1000000000ULL &&
               std::isfinite(s.maxHistoryWeight)&&s.maxHistoryWeight>=0 &&
               s.maxHistoryWeight<=.95f &&
               std::isfinite(s.normalAgreement)&&s.normalAgreement>=0 &&
               s.normalAgreement<=1 &&
               std::isfinite(s.depthThreshold)&&s.depthThreshold>=0 &&
               s.depthThreshold<=.5f &&
               std::isfinite(s.spatialDepthTolerance)&&
               s.spatialDepthTolerance>0&&s.spatialDepthTolerance<=.5f &&
               std::isfinite(s.historyColorClamp)&&s.historyColorClamp>=0 &&
               s.historyColorClamp<=100 &&
               std::isfinite(s.cameraCutMetres)&&s.cameraCutMetres>0;
    }
    gfx::BufferHandle allocate(size_t size,const void* data) const {
        gfx::BufferDesc b;
        b.type=gfx::BufferType::Storage;
        b.usage=gfx::Usage::Immutable;
        b.size=size;b.data=data;
        b.label="LumaWeave fullscreen GPU source/geometry/fence";
        return dev_->createBuffer(b);
    }

    gfx::Device* dev_=nullptr;
    bool vulkan_=false,queueOrdered_=false;
    gfx::ComputeHandle direct_{},denoise_{},pbr_{},pbrDenoise_{};
    std::array<gfx::ComputeHandle,4> vsmDirect_{};
    std::array<bool,4> vsmAttempted_{};
    gfx::ComputeHandle casterExpand_{},casterRefit_{},pbrCaster_{},pbrAlpha_{},pbrAlphaCaster_{},pbrRelief_{},pbrReliefCaster_{},pbrTerrainRelief_{},pbrTerrainReliefCaster_{};
    gfx::ComputeHandle clusterCasterScan_{},clusterCasterExpand_{};
    GiGpuCasterFrameStamp gpuCasterStamp_{},alphaStamp_{};
    bool reliefGeometry_=false,terrainReliefGeometry_=false;
    gfx::TextureHandle raw_{},filtered_[2]{},normalDepth_[2]{};
    gfx::TextureHandle ratio_[2]{};       // half-resolution Exact shadow visibility, ping-pong (setExactShadowDownsample)
    uint32_t ratioIndex_=0;               // the latest ratio pass output
    bool ratioHistory_=false;
    mat4 ratioVP_{};float3 ratioEye_{};
    uint32_t exactShadowDownsample_=1;
    gfx::BufferHandle marker_{},lightBuffer_{},clusterBuffer_{},
                      indexBuffer_{},triangleBuffer_{},nodeBuffer_{};
    LumaWeavePagedGeometryUpload pagedGeometry_;
    bool pagedGeometryActive_=false;
    LumaGpuInputPacket sourcePacket_;
    LumaVsmGpuUpload vsmShadowUpload_;
    LumaVsmCounterReadbacks vsmCounters_;
    bool vsmDiagnostics_=false;
    LumaScreenSettings settings_{};
    uint32_t width_=0,height_=0,confirmedWidth_=0,confirmedHeight_=0;
    uint32_t nodeCount_=0,confirmedIndex_=0,pendingIndex_=0;
    size_t worstCandidates_=0,worstShadowCasters_=0;
    uint64_t sourceRevision_=0,geometryRevision_=0,serial_=0,pendingSerial_=0;
    mat4 previousVP_{},pendingVP_{};
    float3 previousEye_{},pendingEye_{};
    bool sourcesReady_=false,geometryReady_=false,historyValid_=false;
    bool pendingProducesHistory_=false;
    bool confirmedShaded_=false,pendingShaded_=false;
    std::shared_ptr<Fence> pending_;
    uint64_t pendingFence_=0;
    LumaWeaveTextureRetirement retiredTextures_;
    mutable LumaWeaveGraphicsUseGate graphicsReaders_;
};

} // namespace aiverse::render
