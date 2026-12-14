#include <utility>
#include <atomic>
#include "LodDebugPalette.h"
#include "Renderer3D.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/markup/MarkupReactiveReadback.h"
#endif
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLightRegistry.h"
#include "VirtualShadowLocalFeedback.h"
#include "VirtualShadowLocalCasterPages.h"
#include "VirtualShadowSurfaceShaders.h"
#include "LumaWeaveShadowGpuPacket.h"
#include "SunShadowCasterPages.h"
#include "SunShadowTerrainShaders.h"
#include "SunShadowSamplingShaders.h"
#include <cstddef>
#include "RtScene.h"
#include "../gfx/GpuTier.h"
#include "Shaders.h"
#include "MacroTileMeshShaders.h"
#include "SelectionOutlineShaders.h"
#include "Renderer3DMotionShaders.h"
#include "Renderer3DReactiveShaders.h"
#include "NereidWaterReflectionPolicy.h"
#include "NereidRangeBatch.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <set>
#include <tuple>
#include <stdexcept>

namespace aiverse::render {

namespace {
constexpr float kPi = 3.14159265358979f;

struct DrawUniforms { float model[16]; float color[4]; float params[4]; float waterRipples[64]; float waterWakeShapes[64]; float waterWind[4]; float waterHydraulics[4]; float waterRapidColor[4]; float waterFlowRect[4]; };
struct CompactRippleDrawUniforms {
    float model[16],color[4],params[4],range[4];
    float waterWind[4],waterHydraulics[4],waterRapidColor[4],waterFlowRect[4];
};
static_assert(sizeof(DrawUniforms)==NereidRippleAtlas::legacyUniformBytes);
static_assert(sizeof(CompactRippleDrawUniforms)==NereidRippleAtlas::compactUniformBytes);
struct FrameUniforms {
    float viewProj[16];
    float lightViewProj[16];
    float invViewProj[16];
    float sunDir[4], sunColor[4], skyColor[4], groundColor[4], fog[4], camPos[4], shadow[4], quality[4];
    float trace0[4], trace1[4], trace2[4], trace3[4];   // Shaders.h: traced terrain shadows + SSR
    float sunFarViewProj[16], sunFar[4];   // Shaders.h: far sun cascade (setSunShadowCascade)
    // Read only by model shaders built with AIVERSE_REFLECTION_PROBES (ReflectionProbeShaders.h).
    float reflectionProbe[reflection_probe::kUniformVec4 * 4];
};
struct SunVsmExtendedFrameUniforms {
    FrameUniforms base;
    SunVsmSamplingUniforms vsm;
};
static_assert(reflection_probe::kUniformVec4==25);
static_assert(offsetof(SunVsmExtendedFrameUniforms,vsm)==sizeof(FrameUniforms));
static_assert(sizeof(SunVsmExtendedFrameUniforms)<=4096);
void put3(float* d, float3 v, float w) { d[0] = v.x; d[1] = v.y; d[2] = v.z; d[3] = w; }
} // namespace

// ============================== Renderer3D ==============================

bool Renderer3D::mobileGlslBackend(const gfx::Device& dev) {
    const gfx::Backend b = dev.info().backend;
    // WebGPU on the web takes the WebGL2 tiers (16 fragment samplers, web budgets) unless its desktop tier is
    // on (docs/webgpu.md W6f: ?webgputier=desktop on an adapter that binds more than 16 textures per stage).
    return b == gfx::Backend::GLES3 || (b == gfx::Backend::WebGPU && dev.maxFragmentTextureSlots() <= 16) ||
           (b == gfx::Backend::Vulkan && gfx::isMobileGpu(dev.info().name));
}

// Virtual shadow maps (sun and local): Metal, Vulkan and WebGPU's desktop tier (W6f).
bool Renderer3D::vsmBackend(const gfx::Device& dev) {
    const gfx::Backend b = dev.info().backend;
    return b == gfx::Backend::Metal || b == gfx::Backend::Vulkan || (b == gfx::Backend::WebGPU && !mobileGlslBackend(dev));
}

ShadowQuality Renderer3D::defaultQualityFor(const gfx::Device& dev, bool mobile) {
    if (const char* q = std::getenv("AIVERSE_SHADOWS")) { // testing override: off|low|medium|high
        std::string v = q;
        return v == "off" ? ShadowQuality::Off : v == "low" ? ShadowQuality::Low : v == "high" ? ShadowQuality::High : ShadowQuality::Medium;
    }
    const std::string& n = dev.info().name;
    if (n.find("llvmpipe") != std::string::npos || n.find("SwiftShader") != std::string::npos) return ShadowQuality::Low;
    if (mobile) {
        if (gfx::isWeakMobileGpu(n)) return ShadowQuality::Low;   // GpuTier.h
        return ShadowQuality::Medium;
    }
    return ShadowQuality::High;
}

bool Renderer3D::init(gfx::Device& dev) {
    checkGpuDevice(dev);
    // Reinitializing the same instance without shutdown would overwrite live
    // GPU handles and the retirement owners borrowed by LightSystem.
    if(dev_)throw std::logic_error("Renderer3D init: already initialized; call shutdown first");
    if(programRetirement_ && programRetirement_->pendingBatches()!=0)
        throw std::logic_error("Renderer3D cannot reinitialize with pending GPU programs");
    if(targetRetirement_ && targetRetirement_->pendingPairs()!=0)
        throw std::logic_error("Renderer3D cannot reinitialize with pending GPU targets");
    programRetirement_=std::make_unique<GpuProgramRetirement>(
        dev,gpuDeviceLease_);
    targetRetirement_=std::make_unique<OffscreenTargetRetirement>(
        dev,gpuDeviceLease_);
    lights.setTargetRetirement(targetRetirement_.get());
    dev_ = &dev;

    // Allocate as a single transaction. An unsuccessful shader, buffer,
    // texture, LightSystem or trace setup must not leave a half-initialized
    // renderer that a host can mistakenly render or initialize again.
    // Rollback requires a real GPU idle barrier, even for async backends.
    bool initialized = false;
    try {
        initialized = [&]() -> bool {
            gfx::ShaderDesc ls; ls.glslVertex = shaders::kLitVS; ls.glslFragment = shaders::kLitFS; ls.msl = shaders::kLitMSL;
            // Explicit read-only water inspection; no scene/material mutation.
            const char* diagnostic=std::getenv("AIVERSE_NEREID_DIAGNOSTIC");
            const int diagnosticMode=diagnostic && std::string(diagnostic)=="depth"?1:
                diagnostic && std::string(diagnostic)=="coefficients"?2:
                diagnostic && std::string(diagnostic)=="basecolor"?3:
                diagnostic && std::string(diagnostic)=="transmission"?4:
                diagnostic && std::string(diagnostic)=="coverage"?5:
                diagnostic && std::string(diagnostic)=="flow"?6:0;
            std::string diagnosticGlsl,diagnosticMsl;
            if(diagnosticMode){
                const auto prefix="#define AIVERSE_NEREID_DIAGNOSTIC "+std::to_string(diagnosticMode)+"\n";
                diagnosticGlsl=prefix+ls.glslFragment;diagnosticMsl=prefix+ls.msl;
                ls.glslFragment=diagnosticGlsl.c_str();ls.msl=diagnosticMsl.c_str();
            }
            ls.uniformSlots = 3; ls.textureSlots = 7; ls.label = "lit"; // 6: immutable NEREID local flow
            litShader_ = dev.createShader(ls);
            gfx::ShaderDesc ss; ss.glslVertex = shaders::kShadowVS; ss.glslFragment = shaders::kShadowFS; ss.msl = shaders::kShadowMSL;
            ss.uniformSlots = 2; ss.label = "shadow";
            shadowShader_ = dev.createShader(ss);
            gfx::ShaderDesc cs; cs.glslVertex = shaders::kColorVS; cs.glslFragment = shaders::kColorFS; cs.msl = shaders::kColorMSL;
            cs.uniformSlots = 2; cs.label = "color";
            colorShader_ = dev.createShader(cs);
            if (!litShader_.valid() || !shadowShader_.valid() || !colorShader_.valid()) return false;

            gfx::PipelineDesc mp;
            mp.shader = litShader_;
            mp.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            mp.attrs[1] = {1, gfx::VertexFormat::Float3, 12};
            mp.attrs[2] = {2, gfx::VertexFormat::UByte4N, 24};
            mp.attrCount = 3; mp.stride = sizeof(MeshVertex);
            mp.indexType = gfx::IndexType::UInt32;
            litPipe_ = dev.createPipeline(mp);
            mp.blend = gfx::BlendMode::Alpha; mp.depthWrite = false;
            litBlendPipe_ = dev.createPipeline(mp);
            const char* waveLod=std::getenv("AIVERSE_NEREID_WAVE_LOD");
            waveLodDecision_=chooseNereidWaveLodForDevice(
                parseNereidWaveLodMode(waveLod?waveLod:""),
                mobileGlslBackend(dev),diagnosticMode!=0,dev.info().name);
            const char* opticsLod=std::getenv("AIVERSE_NEREID_OPTICS_LOD");
            opticsLodDecision_=chooseNereidOpticsLodForDevice(
                parseNereidWaveLodMode(opticsLod?opticsLod:""),
                mobileGlslBackend(dev),diagnosticMode!=0,dev.info().name);
            gateNereidCombinedLod(waveLodDecision_,opticsLodDecision_,
                                  nereidCombinedLodAccepted(dev.info().name));
            const char* captureMode=std::getenv("AIVERSE_NEREID_CAPTURE_OPT");
            captureDecision_=chooseNereidCaptureForDevice(
                parseNereidWaveLodMode(captureMode?captureMode:""),
                mobileGlslBackend(dev),diagnosticMode!=0,dev.info().name);
            if (mobileGlslBackend(dev) && !diagnosticMode) {
                // Optional sibling of the ordinary transparent mesh pipeline (GLES and Vulkan on mobile GPUs).
                // With deferred GL builds the candidates are not linked here: a blocking link of each one cost
                // the boot frame most of a second on weak phones (#329). resolveNereidMobilePrograms checks them.
                const bool lazyMobile=dev.deferredShaderBuild();
                nereidMobileBaseShader_=ls;nereidMobilePipeDesc_=mp;
                const auto tryMobile=[&](bool waveLod,bool opticsLod) {
                    const std::string fs=std::string("#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n")+
                        (waveLod?"#define AIVERSE_NEREID_WAVE_LOD 1\n":"")+
                        (opticsLod?"#define AIVERSE_NEREID_OPTICS_LOD 1\n":"")+ls.glslFragment;
                    auto desc=ls;
                    desc.glslFragment=fs.c_str();
                    desc.requireLinkedProgram=!lazyMobile;
                    mobileBlendShader_=dev.createShader(desc);
                    if(mobileBlendShader_.valid()){
                        mp.shader=mobileBlendShader_;
                        mobileBlendPipe_=dev.createPipeline(mp);
                    }
                    if(mobileBlendPipe_.valid())return true;
                    // Startup transaction: no draws have used this shader.
                    if(mobileBlendShader_.valid())dev.destroyShader(mobileBlendShader_);
                    mobileBlendShader_={};
                    return false;
                };
                const auto selected=selectNereidMobileLodProgram(
                    waveLodDecision_.requestProgram,opticsLodDecision_.requestProgram,tryMobile);
                mobileWaveLod_=selected.wave;
                mobileOpticsLod_=selected.optics;
                if(waveLodDecision_.requestProgram&&!mobileWaveLod_)
                    std::fprintf(stderr,"[nereid] wave LOD experiment unavailable; using full waves\n");
                if(opticsLodDecision_.requestProgram&&!mobileOpticsLod_)
                    std::fprintf(stderr,"[nereid] optics LOD experiment unavailable; using full optics\n");
                // Exact lite sibling for open-water packets (NereidMobileLite.h), same LOD defines.
                const char* liteMode=std::getenv("AIVERSE_NEREID_MOBILE_LITE");
                mobileLiteRequested_=nereidMobileLiteRequested(parseNereidMobileLiteMode(liteMode?liteMode:""),true,false);
                if(mobileLiteRequested_&&mobileBlendPipe_.valid()){
                    const std::string fs=std::string("#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n#define AIVERSE_NEREID_MOBILE_LITE 1\n")+
                        (mobileWaveLod_?"#define AIVERSE_NEREID_WAVE_LOD 1\n":"")+
                        (mobileOpticsLod_?"#define AIVERSE_NEREID_OPTICS_LOD 1\n":"")+ls.glslFragment;
                    auto desc=ls;
                    desc.glslFragment=fs.c_str();
                    desc.requireLinkedProgram=!lazyMobile;
                    desc.label="NEREID mobile lite";
                    mobileLiteShader_=dev.createShader(desc);
                    if(mobileLiteShader_.valid()){
                        auto litePipe=mp;litePipe.shader=mobileLiteShader_;
                        mobileLitePipe_=dev.createPipeline(litePipe);
                    }
                    if(!mobileLitePipe_.valid()&&mobileLiteShader_.valid()){dev.destroyShader(mobileLiteShader_);mobileLiteShader_={};}
                    std::fprintf(stderr,mobileLitePipe_.valid()?(lazyMobile?"[nereid] mobile lite program queued (wave LOD %d, optics LOD %d)\n":"[nereid] mobile lite program ready (wave LOD %d, optics LOD %d)\n"):
                                 "[nereid] mobile lite program unavailable; using the mobile program\n",int(mobileWaveLod_),int(mobileOpticsLod_));
                }
                nereidMobilePending_=lazyMobile&&mobileBlendPipe_.valid();
                nereidLitePending_=lazyMobile&&mobileLitePipe_.valid();
                const char* atlasMode=std::getenv("AIVERSE_NEREID_RIPPLE_ATLAS");
                rippleAtlasRequested_=atlasMode&&std::strcmp(atlasMode,"1")==0;
#ifndef __EMSCRIPTEN__
                if(rippleAtlasRequested_&&mobileBlendPipe_.valid()&&dev.supports(gfx::PixelFormat::RGBA32F)&&dev.maxFragmentTextureSlots()>=8){
                    const char* selectionMode=std::getenv("AIVERSE_NEREID_RIPPLE_GPU_SELECTION");
                    rippleSchedulerMode_=parseRippleSchedulerMode(selectionMode?selectionMode:"");
                    rippleSchedulerAccepted_=rippleSchedulerAccepted(dev.info().name);
                    const char* feedbackMode=std::getenv("AIVERSE_NEREID_RIPPLE_FEEDBACK");
                    rippleFeedbackEnabled_=feedbackMode&&std::strcmp(feedbackMode,"1")==0;
                    rippleSelectionRequested_=rippleSchedulerRequestsProgram(rippleSchedulerMode_,rippleSchedulerAccepted_);
                    if(rippleSelectionRequested_)rippleSelectionKernel_=createNereidRippleSelection(dev);
                    rippleSelectionShader_=rippleSelectionKernel_.valid();
                    const char* cullMode=std::getenv("AIVERSE_NEREID_RIPPLE_GPU_CULL");
                    rippleGpuCullRequested_=cullMode&&std::strcmp(cullMode,"1")==0;
                    if(rippleGpuCullRequested_&&!rippleSelectionShader_)rippleGpuCullKernel_=createNereidRippleCull(dev);
                    rippleGpuCullShader_=rippleGpuCullKernel_.valid();
                    const std::string vs=std::string("#define AIVERSE_NEREID_RIPPLE_ATLAS 1\n")+ls.glslVertex;
                    const std::string fs=std::string("#define AIVERSE_NEREID_RIPPLE_ATLAS 1\n#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n")+
                        (rippleGpuCullShader_?"#define AIVERSE_NEREID_RIPPLE_GPU_CULL 1\n":"")+
                        (rippleSelectionShader_?"#define AIVERSE_NEREID_RIPPLE_GPU_SELECTION 1\n":"")+
                        (mobileWaveLod_?"#define AIVERSE_NEREID_WAVE_LOD 1\n":"")+
                        (mobileOpticsLod_?"#define AIVERSE_NEREID_OPTICS_LOD 1\n":"")+ls.glslFragment;
                    auto desc=ls;desc.glslVertex=vs.c_str();desc.glslFragment=fs.c_str();
                    desc.textureSlots=rippleSelectionShader_?10:(rippleGpuCullShader_?9:8);desc.requireLinkedProgram=true;desc.label="NEREID ripple atlas";
                    rippleAtlasShader_=dev.createShader(desc);
                    if(rippleAtlasShader_.valid()){
                        auto atlasPipe=mp;atlasPipe.shader=rippleAtlasShader_;
                        rippleAtlasPipe_=dev.createPipeline(atlasPipe);
                    }
                    if(!rippleAtlasPipe_.valid()&&rippleAtlasShader_.valid()){
                        dev.destroyShader(rippleAtlasShader_);rippleAtlasShader_={};
                    }
                }
#endif
            }

            gfx::PipelineDesc sp;
            sp.shader = shadowShader_;
            sp.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            sp.attrCount = 1; sp.stride = sizeof(MeshVertex);
            sp.indexType = gfx::IndexType::UInt32;
            sp.depthOnly = true;
            sp.cull = gfx::CullMode::Back;   // models are closed meshes; back faces would self-shadow less but cost more
            sp.depthBiasConstant = 2.0f; sp.depthBiasSlope = 2.5f;
            shadowPipe_ = dev.createPipeline(sp);

            gfx::PipelineDesc lp;
            lp.shader = colorShader_;
            lp.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            lp.attrs[1] = {1, gfx::VertexFormat::UByte4N, 12};
            lp.attrCount = 2; lp.stride = sizeof(ColorVertex);
            lp.indexType = gfx::IndexType::None;
            lp.primitive = gfx::Primitive::Lines;
            lp.cull = gfx::CullMode::None;
            lp.blend = gfx::BlendMode::Alpha;
            lp.depthWrite = false;
            linePipe_ = dev.createPipeline(lp);
            lp.primitive = gfx::Primitive::Triangles;
            // Flat overlay triangles usually lie ON a surface (debug views of
            // clusters, decals of tools): pull them slightly towards the camera
            // so they do not z-fight with that surface.
            lp.depthBiasConstant = -2.0f; lp.depthBiasSlope = -2.0f;
            triPipe_ = dev.createPipeline(lp);

            gfx::BufferDesc vb; vb.usage = gfx::Usage::Dynamic; vb.size = 64 * 1024;
            lineVB_ = dev.createBuffer(vb);
            triVB_ = dev.createBuffer(vb);
            setShadowQuality(quality_);
            initModels();
            if (!lights.init(dev)) return false;
            if (!initTrace()) return false;
            initSelectionOutline();  // optional editor effect: failure must not break the game renderer
            return litPipe_.valid() && litBlendPipe_.valid() &&
                   shadowPipe_.valid() && linePipe_.valid() && triPipe_.valid() &&
                   lineVB_.valid() && triVB_.valid() && white_.valid() &&
                   black_.valid() && flatNormal_.valid() &&
                   (quality_ == ShadowQuality::Off || shadowMap_.valid());
        }();
    } catch (...) {
        // If idle/cleanup is impossible, shutdown throws and preserves the
        // live owner state instead of freeing potentially in-flight handles.
        shutdown();
        throw;
    }
    if(!initialized)shutdown();
    if(initialized)applyRayTracingEnvironment();
    return initialized;
}

void Renderer3D::retireRenderTargets(gfx::TextureHandle color,
                                     gfx::TextureHandle depth) {
    if(!color.valid() && !depth.valid())return;
    if(targetRetirement_) {
        targetRetirement_->retire(color,depth);
        return;
    }
    // The shared target owner exists throughout normal Renderer3D use.
    // The fallback is for exceptional setup/teardown only. Never destroy
    // GPU-visible resources without a real idle proof, even with no lease.
    if(!dev_) {
        ++unleasedTargetOrphans_;
        return;
    }
    try {
        if(!dev_->waitForResourceIdle()) {
            ++unleasedTargetIdleFailures_;
            ++unleasedTargetOrphans_;
            return;
        }
        if(color.valid())dev_->destroyTexture(color);
        if(depth.valid())dev_->destroyTexture(depth);
    }catch(...) {
        ++unleasedTargetOrphans_;
    }
}

void Renderer3D::setShadowQuality(ShadowQuality q) {
    if(!dev_) {quality_=q;return;}
    checkGpuDevice(*dev_);
    int size=q==ShadowQuality::High?highShadowSize_:
             q==ShadowQuality::Medium?1536:1024;
    if(q==ShadowQuality::Off)size=0;
    static const int sizeOverride=[]{const char* e=std::getenv("AIVERSE_SHADOW_SIZE");return e?std::atoi(e):0;}();
    if(size>0 && sizeOverride>=256)size=std::min(sizeOverride,4096);   // testing
    if(size==shadowSize_ && shadowMap_.valid()) {
        quality_=q;return;
    }
    gfx::TextureDesc td;
    td.width=td.height=std::max(size,16);
    td.format=gfx::PixelFormat::Depth;
    td.renderTarget=true;
    td.compare=false;
    td.filter=gfx::Filter::Nearest;
    auto replacement=dev_->createTexture(td);
    if(!replacement.valid())return; // preserve previous valid shadow target
    retireRenderTargets(shadowMap_);
    shadowMap_=replacement;
    shadowSize_=size;
    quality_=q;
}

bool Renderer3D::requestSunShadowDepthReadback(
    gfx::Device::DepthReadFn callback) const {
    return dev_ && quality_ != ShadowQuality::Off &&
           shadowMap_.valid() && shadowSize_ > 0 &&
           dev_->readDepthTextureAsync(shadowMap_, std::move(callback));
}

bool Renderer3D::requestFarSunShadowDepthReadback(
    gfx::Device::DepthReadFn callback) const {
    return dev_&&dev_->gpuHealthy()&&modelSubmissionMainEncoded_&&
        farShadowActive_&&farRenderThisFrame_&&farSampleValid_&&
        quality_!=ShadowQuality::Off&&quality_!=ShadowQuality::Low&&
        farShadowMap_.valid()&&farShadowSize_>0&&
        dev_->readDepthTextureAsync(farShadowMap_,std::move(callback));
}

bool Renderer3D::requestPlanarReflectionColorReadback(
    gfx::Device::ColorReadFn callback) const {
    return dev_ && reflectionPlaneValid_ &&
           lights.requestPlanarReflectionColorReadback(std::move(callback));
}

void Renderer3D::shutdown() {
    strataMetalIcbRequests_.clear();
    macroInspectedTiers_.clear();macroInspectedModel_=nullptr;
    if (!dev_) return;
    checkGpuDevice(*dev_);
    releaseRayTracedReflections();   // RT material tables (deferred buffer destruction)
    rtScene_.reset();   // ray tracing scene: retire BLAS/TLAS before the device idle barrier
    releaseRayTracingDeform();   // RT pose buffers (deferred destruction)
    releaseAutomaticAoCapture();
    // Live renderer shaders and buffers also require a completed GPU frame.
    if(!dev_->waitForResourceIdle())
        throw std::runtime_error("Renderer3D shutdown: GPU idle barrier failed");
    if(localVsmFeedback_){localVsmFeedback_->releaseAfterIdle();localVsmFeedback_.reset();}
    localVsmRegistry_.reset();
    if(localVsmCasterPages_){localVsmCasterPages_->releaseAfterIdle();localVsmCasterPages_.reset();}
    if(sunVsmReceiverFeedback_) {
        sunVsmReceiverFeedback_->releaseAfterIdle();
        sunVsmReceiverFeedback_.reset();
    }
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
    if(sunVsmCasterPages_){sunVsmCasterPages_->releaseAfterIdle();sunVsmCasterPages_.reset();}
    for(auto& pipe:sunVsmRigidModelPipes_){if(pipe.valid())dev_->destroyPipeline(pipe);pipe={};}
    if(sunVsmTerrainPipe_.valid())dev_->destroyPipeline(sunVsmTerrainPipe_);
    if(sunVsmTerrainShader_.valid())dev_->destroyShader(sunVsmTerrainShader_);
    sunVsmTerrainPipe_={};sunVsmTerrainShader_={};sunVsmTerrainAttempted_=false;
    sunVsmCasterRequested_=sunVsmCasterCollecting_=sunVsmCasterPipesAttempted_=false;sunVsmCasterEpoch_=sunVsmAlphaEpoch_=0;sunVsmSplitRequested_=false;sunVsmPageJobs_=kSunVsmMaxPageJobs;
    for(auto pipe:sunVsmLitPipe_)if(pipe.valid())dev_->destroyPipeline(pipe);
    if(localVsmSurfacePipe_.valid())dev_->destroyPipeline(localVsmSurfacePipe_);
    if(localVsmSurfaceShader_.valid())dev_->destroyShader(localVsmSurfaceShader_);
    localVsmSurfacePipe_={};localVsmSurfaceShader_={};localVsmSurfaceAttempted_=false;
    for(auto shader:sunVsmLitShader_)if(shader.valid())dev_->destroyShader(shader);
    sunVsmLitPipe_={};sunVsmLitShader_={};sunVsmLitAttempted_={};
    sunVsmColourRequested_=sunVsmColourPass_=false;sunVsmLightingStats_={};
    sunVsmFixedTerrainBase_=false;
    if(!macroTileScratch_.shutdown(*dev_))
        throw std::runtime_error("Renderer3D shutdown: MACRO tile scratch completion failed");
    macroReplayViewScheduler_.clear();
    // Successful full-device idle is required when shader cache generations
    // are still pending. Failed completion cannot silently discard them.
    if(programRetirement_ && !programRetirement_->drain())
        throw std::runtime_error(
            "Renderer3D shutdown: pending GPU shader/pipeline completion");
    gpuHiZ_.releaseAfterIdle(*dev_);
    gpuHiZEarly_={};gpuHiZReplay_.clear();gpuHiZRetests_=0;
    gpuModelCommands_.release(*dev_);
    persistentCull_.release(*dev_);
    if (shadowCompareView_.valid()) dev_->destroyTextureView(shadowCompareView_);
    if (shadowCompareSampler_.valid()) dev_->destroySampler(shadowCompareSampler_);
    shadowCompareView_ = {}; shadowCompareSampler_ = {}; shadowCompareViewFor_ = 0;
    if (persistentUpload_) {
        persistentUpload_->release();
        persistentUpload_.reset();
    }
    persistentIds_.clear();
    persistentScene_ = {};
    staticModelCaches_.clear();
    staticRenderPackets_.clear();
    staticModelEligibility_.clear();
    staticMaterialOwners_.clear();
    staticMaterialOwnerBytes_ = 0;
    staticMaterialOwnerSerial_ = 0;
    staticMaterialOwnerEpoch_ = 0;
    staticRenderPacketBytes_ = 0;
    staticModelCacheEpoch_ = 0;
    staticRenderPacketEpoch_ = 0;
    staticEligibilityEpoch_ = 0;
    cpuMdiAdaptive_ = {};
    cpuMdiPages_.clear();
    cpuMdiPageEpoch_ = 0;
    cpuMdiPageStats_ = {};
    staticCrossPreflight_.release();
    for (auto& [id, history] : objectMotionViews_) {
        if (history.target.valid()) dev_->destroyTexture(history.target);
        if (history.depth.valid()) dev_->destroyTexture(history.depth);
        if (history.reactive.valid()) dev_->destroyTexture(history.reactive);
    }
    objectMotionViews_.clear();
    // Renderer shutdown must occur at the existing host's confirmed
    // GPU-idle teardown point. Quarantined textures are not discarded.
    drainObjectMotionAfterGpuIdle();
    motionLastSubmittedFence_ = 0;
    if (objectMotionPipeline_.valid()) dev_->destroyPipeline(objectMotionPipeline_);
    if (objectMotionShader_.valid()) dev_->destroyShader(objectMotionShader_);
    if (objectMotionInstancedPipeline_.valid()) dev_->destroyPipeline(objectMotionInstancedPipeline_);
    if (objectMotionInstancedShader_.valid()) dev_->destroyShader(objectMotionInstancedShader_);
    if (objectMotionDeformedPipeline_.valid()) dev_->destroyPipeline(objectMotionDeformedPipeline_);
    if (objectMotionDeformedShader_.valid()) dev_->destroyShader(objectMotionDeformedShader_);
    if (objectMotionBakedPipeline_.valid()) dev_->destroyPipeline(objectMotionBakedPipeline_);
    if (objectMotionBakedShader_.valid()) dev_->destroyShader(objectMotionBakedShader_);
    if (objectMotionMaskedPipeline_.valid()) dev_->destroyPipeline(objectMotionMaskedPipeline_);
    if (objectMotionMaskedShader_.valid()) dev_->destroyShader(objectMotionMaskedShader_);
    if (objectMotionReactivePipeline_.valid()) dev_->destroyPipeline(objectMotionReactivePipeline_);
    if (objectMotionReactiveMeshPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveMeshPipeline_);
    if (objectMotionReactiveCutoutPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveCutoutPipeline_);
    if (objectMotionReactiveCutoutShader_.valid()) dev_->destroyShader(objectMotionReactiveCutoutShader_);
    if (objectMotionReactiveShader_.valid()) dev_->destroyShader(objectMotionReactiveShader_);
    objectMotionPipeline_ = {}; objectMotionShader_ = {};
    objectMotionInstancedPipeline_ = {}; objectMotionInstancedShader_ = {};
    objectMotionDeformedPipeline_ = {}; objectMotionDeformedShader_ = {};
    objectMotionBakedPipeline_ = {}; objectMotionBakedShader_ = {};
    objectMotionMaskedPipeline_ = {}; objectMotionMaskedShader_ = {};
    objectMotionReactivePipeline_ = {}; objectMotionReactiveShader_ = {};
    objectMotionReactiveCutoutPipeline_ = {}; objectMotionReactiveCutoutShader_ = {};
    objectMotionReactiveMeshPipeline_ = {};
    if (objectMotionReactiveSkinPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveSkinPipeline_);
    if (objectMotionReactiveSkinShader_.valid()) dev_->destroyShader(objectMotionReactiveSkinShader_);
    if (objectMotionReactiveBakedPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveBakedPipeline_);
    if (objectMotionReactiveBakedShader_.valid()) dev_->destroyShader(objectMotionReactiveBakedShader_);
    objectMotionReactiveSkinPipeline_ = {}; objectMotionReactiveSkinShader_ = {};
    objectMotionReactiveBakedPipeline_ = {}; objectMotionReactiveBakedShader_ = {};
    // Release per-view custom leases after the confirmed idle barrier.
    // Leave unrelated model submission teardown to its existing owner.
    custom_.clear();sunVsmRoadOverlayCount_=sunVsmGroundOverlayCount_=sunVsmGameplayOverlayCount_=0;customOpaque_.clear();customShadow_.clear();customFeedback_.clear();
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    customSpotShadow_.clear();customPlanarMirror_.clear();customAuxiliaryStats_={};
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    motionReactiveDraws_.clear();
    displayDraws_.clear();
    macroOpaqueTilePass_={};
    shutdownModels();
    lights.shutdown();
    lights.setTargetRetirement(nullptr);
    shutdownTrace();
    shutdownPlanarMirrors();
    shutdownReflectionProbes();
    retireRenderTargets(shadowMap_);
    shadowMap_={};
    retireRenderTargets(farShadowMap_);
    farShadowMap_={}; farShadowSize_=0; farShadowActive_=farRenderThisFrame_=farSampleValid_=false;
    if(lineVB_.valid())dev_->destroyBuffer(lineVB_);
    if(triVB_.valid())dev_->destroyBuffer(triVB_);
    lineVB_=triVB_={};
    retireRenderTargets(sceneSelectionMask_);
    sceneSelectionMask_={};
    retireRenderTargets(surfaceGBuffer_);
    surfaceGBuffer_={}; surfaceGBufferW_=surfaceGBufferH_=0; surfaceGBufferStatus_={};
    for (auto& t : specularGBuffer_) { retireRenderTargets(t); t = {}; }
    retireRenderTargets(indirectDiffuseGBuffer_,indirectDiffuseOutput_);retireRenderTargets(aoReplaySurface_);aoReplaySurface_={};resetAoReplay();
    indirectDiffuseGBuffer_=indirectDiffuseOutput_={};indirectDiffuseGBufferPass_=indirectDiffuseGBufferBroken_=false;
    retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};aoMotionRasterPass_=aoMotionRasterBroken_=false;
    aoMotionViews_.clear();aoMotionRows_.clear();aoMotionPreviousPoses_.clear();aoMotionNextSurfaceId_=1;
    aoMotionDeformedRasterPass_=aoMotionIdentityFloat32_=false;
    if (sceneSelectionTriangle_.valid()) dev_->destroyBuffer(sceneSelectionTriangle_);
    sceneSelectionTriangle_={};
    if (sceneSelectionPrimitiveMaskPipe_.valid())
        dev_->destroyPipeline(sceneSelectionPrimitiveMaskPipe_);
    sceneSelectionPrimitiveMaskPipe_={};
    for (auto p : {sceneSelectionEdgePipe8_, sceneSelectionEdgePipeHdr_})
        if (p.valid()) dev_->destroyPipeline(p);
    sceneSelectionEdgePipe8_=sceneSelectionEdgePipeHdr_={};
    if (sceneSelectionEdgeShader_.valid())
        dev_->destroyShader(sceneSelectionEdgeShader_);
    sceneSelectionEdgeShader_={};
    for(auto p:macroTileMeshPipes_)if(p.valid())dev_->destroyPipeline(p);
    for(auto s:macroTileMeshShaders_)if(s.valid())dev_->destroyShader(s);
    macroTileMeshPipes_={};macroTileMeshShaders_={};macroTileMeshAttempted_=false;
    destroyRippleAtlasPoolAfterIdle();
    for (auto p : {litPipe_, litBlendPipe_, mobileBlendPipe_, mobileLitePipe_, rippleAtlasPipe_, nereidDualReflectionPipe_, shadowPipe_, linePipe_, triPipe_})
        if(p.valid())dev_->destroyPipeline(p);
    for (auto s : {litShader_, mobileBlendShader_, mobileLiteShader_, rippleAtlasShader_, nereidDualReflectionShader_, shadowShader_, colorShader_})
        if(s.valid())dev_->destroyShader(s);
    mobileLitePipe_={};mobileLiteShader_={};mobileLiteRequested_=packLiteRipples_=false;
    litPipe_=litBlendPipe_=mobileBlendPipe_=shadowPipe_=linePipe_=triPipe_={};
    litShader_=mobileBlendShader_=shadowShader_=colorShader_={};
    rippleAtlasShader_={};rippleAtlasPipe_={};rippleAtlasRequested_=false;rippleAtlasStats_={};
    nereidDualReflectionShader_={};nereidDualReflectionPipe_={};nereidDualReflectionAttempted_=nereidDualReflectionPipelineReady_=false;
    nereidTaggedReflectionSeen_=nereidDualReflectionWarm_=false;
    mobileWaveLod_=mobileOpticsLod_=false;
    nereidMobilePending_=nereidLitePending_=false;
    waveLodDecision_={};opticsLodDecision_={};captureDecision_={};captureTransferStats_={};
    shadowSize_=0;
    if(targetRetirement_ && !targetRetirement_->drain())
        throw std::runtime_error(
            "Renderer3D shutdown: pending GPU render target completion");
    targetRetirement_.reset();
    programRetirement_.reset();
    strataDiagnosticViewFrame_=0;
    dev_ = nullptr;
}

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

void Renderer3D::computeShadowMatrix(const Camera& cam, float aspect) {
    // Fit an orthographic light frustum around the part of the ground the camera sees.
    float3 pts[8];
    int n = 0;
    const float w = 1000.0f, h = w / aspect;
    const float sx[4] = {0, w, 0, w}, sy[4] = {0, 0, h, h};
    for (int i = 0; i < 4; ++i) {
        float3 g;
        if (!cam.screenToGround(sx[i], sy[i], w, h, g) || length(g - cam.target) > cam.distance * 3.0f) {
            float3 o, d;
            cam.screenRay(sx[i], sy[i], w, h, o, d);
            float3 flatD = normalize(float3{d.x, 0, d.z});
            g = cam.target + flatD * (cam.distance * 1.6f);
        }
        pts[n++] = g;
        pts[n++] = g + float3{0, 5.0f, 0}; // tall objects
    }
    if (hasShadowBounds_) {
        n=0;
        for(int z=0;z<2;++z)for(int y=0;y<2;++y)for(int x=0;x<2;++x)
            pts[n++]={x?shadowBoundsMax_.x:shadowBoundsMin_.x,y?shadowBoundsMax_.y:shadowBoundsMin_.y,z?shadowBoundsMax_.z:shadowBoundsMin_.z};
    }
    const float3 center=hasShadowBounds_?(shadowBoundsMin_+shadowBoundsMax_)*.5f:cam.target;
    float3 L = normalize(lighting.sunDir);
    float3 up = std::fabs(L.y) > 0.99f ? float3{0, 0, 1} : float3{0, 1, 0};
    mat4 view = mat4::lookAt(center + L * 60.0f, center, up);
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (int i = 0; i < n; ++i) {
        float3 p = view.transformPoint(pts[i]);
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
    }
    // texel snapping keeps shadow edges stable while the camera pans
    float size = std::max(maxX - minX, maxY - minY) + shadowLateralPadding_;
    float texel = size / float(std::max(shadowSize_, 16));
    shadowTexelWorld_ = texel;
    shadowExtent_ = size;
    float cx = std::floor((minX + maxX) * 0.5f / texel) * texel, cy = std::floor((minY + maxY) * 0.5f / texel) * texel;
    mat4 proj = mat4::ortho(cx - size * 0.5f, cx + size * 0.5f, cy - size * 0.5f, cy + size * 0.5f,
                            -maxZ - shadowNearPadding_, -minZ + shadowFarPadding_, dev_->info().clipDepthZeroToOne);
    lightViewProj_ = proj * view;
}

bool Renderer3D::setSunShadowCascade(float farRadius, int size) {
    if (!std::isfinite(farRadius) || farRadius <= 0.0f) {
        farShadowRadius_ = 0.0f; farShadowActive_ = farRenderThisFrame_ = farSampleValid_ = false;
        if (dev_ && farShadowMap_.valid()) retireRenderTargets(farShadowMap_);
        farShadowMap_ = {};
        farShadowSize_ = 0;
        return true;
    }
    if (!dev_ || dev_->maxFragmentTextureSlots() <= kSunFarShadowSlot) return false;
    const auto backend = dev_->info().backend;
    if (backend != gfx::Backend::Metal && backend != gfx::Backend::Vulkan) return false;
    size = std::clamp(size, 512, 8192);
    if (!farShadowMap_.valid() || farShadowSize_ != size) {
        gfx::TextureDesc td;
        td.width = td.height = size;
        td.format = gfx::PixelFormat::Depth;
        td.renderTarget = true;
        td.compare = false;
        td.filter = gfx::Filter::Nearest;
        td.label = "sun shadow far cascade";
        auto replacement = dev_->createTexture(td);
        if (!replacement.valid()) return false;
        retireRenderTargets(farShadowMap_);
        farShadowMap_ = replacement;
        farShadowSize_ = size;
        farSampleValid_ = false;
    }
    if (std::min(farRadius, 20000.0f) != farShadowRadius_) farSampleValid_ = false;
    farShadowRadius_ = std::min(farRadius, 20000.0f);
    return true;
}

// The far cascade covers a square of 2 * radius around a point half a radius ahead of the eye
// (flattened view direction), so the map spends its texels where the camera looks.
void Renderer3D::computeFarShadowMatrix(const Camera& cam) {
    farShadowActive_ = farRenderThisFrame_ = false;
    if (quality_ == ShadowQuality::Off || quality_ == ShadowQuality::Low) {
        // Keep the allocation across governor transitions but refresh before sampling again.
        farSampleValid_ = false;
        return;
    }
    if (farShadowRadius_ <= 0.0f || !farShadowMap_.valid() || farShadowSize_ <= 0 || !dev_ ||
        cam.ortho) return;   // independent of setShadowBounds (the near map)
    const float R = farShadowRadius_;
    const float3 eye = cam.eye();
    float3 fwd = cam.target - eye;
    fwd.y = 0.0f;
    const float fl = length(fwd);
    fwd = fl > 1e-4f ? fwd * (1.0f / fl) : float3{0, 0, 1};
    const float3 center = eye + fwd * (R * 0.5f);
    const float halfH = std::max(R * 0.35f, 150.0f);
    const float3 L = normalize(lighting.sunDir);
    const float3 up = std::fabs(L.y) > 0.99f ? float3{0, 0, 1} : float3{0, 1, 0};
    const mat4 view = mat4::lookAt(center + L * 60.0f, center, up);
    float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f, minZ = 1e30f, maxZ = -1e30f;
    for (int i = 0; i < 8; ++i) {
        const float3 c = center + float3{(i & 1) ? R : -R, (i & 2) ? halfH : -halfH, (i & 4) ? R : -R};
        const float3 p = view.transformPoint(c);
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
    }
    const float size = std::max(maxX - minX, maxY - minY) + 2.0f;
    const float texel = size / float(farShadowSize_);
    const float cx = std::floor((minX + maxX) * 0.5f / texel) * texel, cy = std::floor((minY + maxY) * 0.5f / texel) * texel;
    const float zn = -maxZ - 600.0f, zf = -minZ + 10.0f;   // casters up to 600 m towards the sun
    const mat4 proj = mat4::ortho(cx - size * 0.5f, cx + size * 0.5f, cy - size * 0.5f, cy + size * 0.5f,
                                  zn, zf, dev_->info().clipDepthZeroToOne);
    farLightViewProj_ = proj * view;
    farShadowTexelWorld_ = texel;
    farShadowDepthRange_ = std::max(zf - zn, 1.0f);
    farShadowActive_ = true;
    farRenderThisFrame_ = !farSampleValid_ || dot(L, farSampleSunDir_) < 0.99999f ||
                          ++farFramesSince_ >= farRefreshFrames_;
}

bool Renderer3D::setSunVsmAudience(const SunVsmAudience& scope){
    if(!scope.unrestricted()||scope.layers!=visibilityMask_||sunVsmBorrowRequested_||sunVsmCasterRequested_||
       sunVsmFeedbackEpoch_||localVsmFeedbackEpoch_||modelDrawInvocation_||
       !modelItems_.empty()||!items_.empty()||modelSubmissionMainEncoded_)return false;
    sunVsmAudience_=scope;return true;
}

std::weak_ptr<const SunVsmPagePublication> Renderer3D::publishSunVsmForViews(uint64_t ownerPublication){
    if(!dev_||!sunVsmLightingStats_.admitted||sunVsmBorrowRequested_||sunVsmAudienceChanged_||
       !sunVsmCasterPages_||!sunVsmReceiverFeedback_||!dev_->gpuHealthy())return {};
    const auto& projection=sunVsmReceiverFeedback_->projection();
    if(projection.audience!=sunVsmAudience_||projection.worldEpoch!=sunVsmCasterEpoch_)return {};
    return sunVsmCasterPages_->publishForViews(*dev_,projection,ownerPublication);
}

bool Renderer3D::requestBorrowedSunVsmLighting(std::weak_ptr<const SunVsmPagePublication> source,
        const SunVsmAudience& audience,uint64_t ownerPublication,uint64_t worldEpoch){
    auto publication=source.lock();
    if(!dev_||!publication||!publication->readable(*dev_,audience,ownerPublication,worldEpoch)||
       !dev_->gpuHealthy()||!geometryMainView_||auxiliaryModelPass_||quality_!=ShadowQuality::High||
       sunVsmColourRequested_||sunVsmCasterRequested_||localVsmCasterRequested_||
       hwShadowCompare_||mobileGlslBackend(*dev_)||modelMultiDrawEnabled_||gpuAuthoredDrawEnabled_||
       dev_->maxUniformBytes()<sizeof(SunVsmExtendedFrameUniforms)||
       dev_->maxFragmentTextureSlots()<=(publication->binding.split()?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot)||
       !vsmBackend(*dev_)||
       !setSunVsmAudience(audience))return false;
    sunVsmBorrowed_=std::move(source);sunVsmBorrowRequested_=true;
    sunVsmBorrowOwner_=ownerPublication;sunVsmBorrowEpoch_=worldEpoch;
    sunVsmSplitRequested_=publication->binding.split();
    sunVsmColourRequested_=true;sunVsmLightingStats_.requested=true;
    return true;
}

bool Renderer3D::requestCheckedBorrowedSunVsmLighting(std::weak_ptr<const SunVsmPagePublication> source,
        const SunVsmAudience& audience,uint64_t ownerPublication,uint64_t worldEpoch,uint64_t alphaEpoch){
    auto publication=source.lock();
    if(!dev_||!publication||!publication->cohort.valid()||!sunVsmCasterPages_||
       !sunVsmCasterPages_->sameFenceOwner(*dev_)||!sunVsmCasterPages_->ownsPublication(*publication)||modelLodEnabled_)return false;
    const bool fixedTerrain=publication->cohort.hasFixedTerrain();
    if(fixedTerrain&&!sunVsmFixedTerrainEye(cam_.eye()))return false;
    if(!requestBorrowedSunVsmLighting(source,audience,ownerPublication,worldEpoch))return false;
    sunVsmFixedTerrainBase_=fixedTerrain;
    sunVsmBorrowChecked_=true;sunVsmBorrowMatched_=false;
    sunVsmCasterEpoch_=worldEpoch;sunVsmAlphaEpoch_=alphaEpoch;
    // Reuse the reset write-side CPU roster, but never update/allocate atlas.
    sunVsmCasterCollecting_=true;return true;
}

std::shared_ptr<const SunVsmPagePublication> Renderer3D::currentBorrowedSunVsm()const{
    if(!sunVsmBorrowRequested_||(sunVsmBorrowChecked_&&!sunVsmBorrowMatched_)||!dev_||sunVsmAudienceChanged_||
       sunVsmAudience_.layers!=visibilityMask_||!dev_->gpuHealthy())return {};
    auto source=sunVsmBorrowed_.lock();
    if(!source||!source->readable(*dev_,sunVsmAudience_,sunVsmBorrowOwner_,sunVsmBorrowEpoch_)||
       !sunVsmFinitePoint(lighting.sunDir)||length(lighting.sunDir)<1e-6f||
       !std::isfinite(length(lighting.sunDir))||
       !sunVsmSamePoint(normalize(lighting.sunDir),source->projection.towardsSun))return {};
    return source;
}

bool Renderer3D::setSunVsmSecondaryDemand(const SunVsmSecondaryDemand& demand){
    if(!sunVsmCasterRequested_||!sunVsmCasterCollecting_||sunVsmBorrowRequested_||localVsmOnly_||
       sunVsmAudienceChanged_||!sunVsmAudience_.unrestricted()||!sunVsmAudience_.audience||
       modelDrawInvocation_||!modelItems_.empty()||!items_.empty()||!customShadow_.empty()||
       !customOpaque_.empty()||modelSubmissionMainEncoded_||!demand.bounded())return false;
    for(const auto& view:demand.views)if(view.sourceDevice!=dev_)return false;
    if(demand.views.empty()){sunVsmSecondaryDemand_.reset();return true;}
    try{sunVsmSecondaryDemand_=std::make_shared<const SunVsmSecondaryDemand>(demand);}
    catch(...){return false;}
    return true;
}

bool Renderer3D::requestSecondarySunVsmFeedback(std::shared_ptr<SunShadowReceiverFeedback> producer,
        const SunVsmAudience& audience,const SunVsmWorldBounds& bounds,uint64_t epoch){
    if(!dev_||!producer||!producer->ready()||!producer->belongsTo(*dev_)||
       producer==sunVsmReceiverFeedback_||!epoch||!bounds.valid()||!audience.audience||
       !audience.unrestricted()||audience.layers!=visibilityMask_||!geometryMainView_||
       auxiliaryModelPass_||sunVsmCasterRequested_||sunVsmFeedbackEpoch_||
       sunVsmSecondaryFeedback_||modelDrawInvocation_||!items_.empty()||!modelItems_.empty()||
       !customShadow_.empty()||!customOpaque_.empty()||modelSubmissionMainEncoded_)return false;
    sunVsmSecondaryFeedback_=std::move(producer);sunVsmSecondaryFeedbackBounds_={true,bounds.lo,bounds.hi};
    sunVsmSecondaryFeedbackAudience_=audience;sunVsmSecondaryFeedbackEpoch_=epoch;return true;
}

bool Renderer3D::setSunVsmSourceBounds(float3 lo,float3 hi){
    if(!SunVsmWorldBounds{lo,hi}.valid())return false;
    if(sunVsmCasterRequested_||sunVsmFeedbackEpoch_)
        return sunVsmCasterRequested_&&sunVsmCasterCollecting_&&sunVsmSourceBounds_.set&&
            !modelDrawInvocation_&&modelItems_.empty()&&items_.empty()&&
            customShadow_.empty()&&customOpaque_.empty()&&!modelSubmissionMainEncoded_&&
            sunVsmSamePoint(lo,sunVsmSourceBounds_.lo)&&sunVsmSamePoint(hi,sunVsmSourceBounds_.hi);
    sunVsmSourceBounds_={true,lo,hi};return true;
}

bool Renderer3D::requestSunVsmCasterPages(uint64_t epoch,uint64_t alphaEpoch,bool split,int pageJobs) {
    if(!epoch||!dev_||!dev_->supportsPersistentDepthAtlas()||
       sunVsmBorrowRequested_||!sunVsmAudience_.unrestricted()||sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !geometryMainView_||auxiliaryModelPass_||(!hasShadowBounds_&&!sunVsmSourceBounds_.set)||
       quality_!=ShadowQuality::High||modelDrawInvocation_||!modelItems_.empty()||
       !items_.empty()||!customShadow_.empty()||!customOpaque_.empty()||modelSubmissionMainEncoded_||
       sunVsmCasterRequested_)return false;
    const auto source=sunVsmSourceBounds_.set?sunVsmSourceBounds_:shadowBoundsState();
    const SunVsmWorldBounds envelope{source.lo,source.hi};
    if(!envelope.valid())return false;
    sunVsmSourceBounds_=source;
    if(!sunVsmCasterPages_)sunVsmCasterPages_=std::make_shared<SunVsmCasterPages>(vsmDirectionalPhysicalPages_);
    sunVsmCasterPages_->begin();
    sunVsmCasterRequested_=sunVsmCasterCollecting_=true;sunVsmCasterEpoch_=epoch;sunVsmAlphaEpoch_=alphaEpoch;sunVsmSplitRequested_=split;
    sunVsmPageJobs_=clampSunVsmPageJobs(pageJobs);
    requestSunVsmReceiverFeedback(epoch);
    return true;
}

bool Renderer3D::configureVirtualShadowPagePools(int totalPages,int directionalPerDomain,int localPages){
    if(sunVsmCasterPages_||localVsmCasterPages_)return false;
    const VirtualShadowPoolBudget budget{totalPages,directionalPerDomain,localPages};
    if(!budget.valid())return false;
    vsmDirectionalPhysicalPages_=directionalPerDomain;vsmLocalPhysicalPages_=localPages;
    return true;
}
bool Renderer3D::requestLocalVsmCasterPages(uint64_t epoch,uint64_t alphaEpoch,
        size_t faceBudget,int totalPageJobs){
    if(!epoch||!faceBudget||localVsmCasterRequested_||modelDrawInvocation_||
       !modelItems_.empty()||!items_.empty()||modelSubmissionMainEncoded_)return false;
    const int jobs=clampSunVsmPageJobs(totalPageJobs);
    if(sunVsmCasterRequested_){
        if(!sunVsmCasterCollecting_||sunVsmCasterEpoch_!=epoch||
           sunVsmAlphaEpoch_!=alphaEpoch||sunVsmPageJobs_!=jobs)return false;
    }else{
        if(!requestSunVsmCasterPages(epoch,alphaEpoch,false,jobs))return false;
        localVsmOnly_=true;sunVsmFeedbackEpoch_=0;
    }
    localVsmCasterRequested_=true;
    requestLocalVsmReceiverFeedback(epoch,faceBudget);
    return true;
}
bool Renderer3D::requestLocalVsmSurfaceLighting(uint64_t epoch,uint64_t alphaEpoch,
        size_t faceBudget,int totalPageJobs){
    if(!dev_||!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),sunVsmColourRequested_)||
       dev_->maxUniformBytes()<sizeof(LocalVsmSurfaceUniforms)||
       !vsmBackend(*dev_))return false;
    if(!requestLocalVsmCasterPages(epoch,alphaEpoch,faceBudget,totalPageJobs))return false;
    localVsmSurfaceRequested_=true;localVsmSurfaceStats_.requested=true;return true;
}
bool Renderer3D::requestLocalVsmLumaCasterPages(const LumaWeaveRegistry& sources,
        uint64_t epoch,uint64_t alphaEpoch,size_t faceBudget,int totalPageJobs,uint64_t geometryRevision){
    // Snapshot the authoritative Luma registry, never enqueue into legacy.
    std::shared_ptr<const LumaWeaveRegistry> snapshot;
    try{snapshot=std::make_shared<const LumaWeaveRegistry>(sources);}catch(...){return false;}
    if(!requestLocalVsmCasterPages(epoch,alphaEpoch,faceBudget,totalPageJobs))return false;
    localVsmLumaSources_=std::move(snapshot);localVsmLumaGeometryRevision_=geometryRevision;return true;
}

bool Renderer3D::buildLumaVsmGpuPacket(const LumaGpuInputPacket& sources,uint64_t geometryRevision,
        LumaVsmGpuPacket& out)const{
    out={};
    if(!dev_||!dev_->gpuHealthy()||!geometryMainView_||auxiliaryModelPass_||
       lights.count()!=0||!localVsmLumaSources_||!localVsmCasterPages_||!geometryRevision||
       geometryRevision!=localVsmLumaGeometryRevision_||!sunVsmCasterEpoch_||
       !localVsmCasterPages_->stats().complete)return false;
    const auto fence=dev_->gpuSubmissionFence();
    const auto binding=localVsmCasterPages_->bindingForFrame(fence);
    return packLumaVsmGpuPacket(*localVsmLumaSources_,sources,binding,
        localVsmCasterPages_->projections(),
        {sunVsmCasterEpoch_,geometryRevision,sources.sourceRevision,fence},out);
}
const SunShadowReceiverFeedback* Renderer3D::sunVsmStreamingFeedback()const {
    // Advisory previous completed feedback, before any new residency
    // mutation. Do not initialize, capture or consume GPU feedback here.
    if(localVsmOnly_||!sunVsmCasterCollecting_||!sunVsmCasterRequested_||!sunVsmPageJobs_||
       !dev_||!geometryMainView_||auxiliaryModelPass_||!sunVsmReceiverFeedback_||
       !sunVsmSourceBounds_.set||quality_!=ShadowQuality::High)return nullptr;
    const auto& feedback=*sunVsmReceiverFeedback_;
    const auto& p=feedback.projection();
    const auto& stats=feedback.stats();
    if(!feedback.ready()||!p.valid()||p.worldEpoch!=sunVsmCasterEpoch_||
       p.audience!=sunVsmAudience_||sunVsmAudienceChanged_||
       stats.expired||!stats.validFrame||feedback.requests().empty()||
       !sunVsmFeedbackFresh(stats.consumedFence,dev_->gpuSubmissionFence()))return nullptr;
    // The light basis and depth interval must still describe this view.
    SunVsmProjectionTracker current;
    if(!current.update(lighting.sunDir,{sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},
                       sunVsmCasterEpoch_,sunVsmAudience_))return nullptr;
    const auto& q=current.projection();
    if(!sunVsmSamePoint(p.towardsSun,q.towardsSun)||!sunVsmSamePoint(p.right,q.right)||
       !sunVsmSamePoint(p.up,q.up)||p.minLightZ!=q.minLightZ||p.maxLightZ!=q.maxLightZ||
       !sunVsmSameFeedbackFrame(feedback.frame(),p.frameAt(cam_.target)))return nullptr;
    return &feedback;
}

bool Renderer3D::sunVsmContainsSourceBounds(float3 lo,float3 hi)const noexcept {
    return sunVsmCasterCollecting_&&sunVsmSourceBounds_.set&&
        sunVsmContainsBounds({sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},{lo,hi});
}

void Renderer3D::rejectSunVsmCasterSource() noexcept {
    if(sunVsmCasterCollecting_&&sunVsmCasterPages_)
        sunVsmCasterPages_->roster().refuse(SunVsmCasterRefusal::Incomplete);
}

bool Renderer3D::setSunVsmFixedTerrainBase(bool enabled){
    if(sunVsmCasterRequested_||sunVsmCasterCollecting_||sunVsmBorrowRequested_||
       !items_.empty()||!modelItems_.empty()||!customOpaque_.empty()||!customShadow_.empty()||
       modelDrawInvocation_||modelSubmissionMainEncoded_)return false;
    if(enabled&&(!dev_||!geometryMainView_||auxiliaryModelPass_||!sunVsmFixedTerrainEye(cam_.eye())))return false;
    sunVsmFixedTerrainBase_=enabled;return true;
}
bool Renderer3D::addSunVsmTerrainCasterSource(const SunVsmCasterDraw& record){
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return false;
    const auto eye=cam_.eye();
    if(!dev_||!geometryMainView_||auxiliaryModelPass_||
       record.layout!=SunVsmCasterLayout::Terrain||!record.valid()||
       record.terrainFence!=dev_->gpuSubmissionFence()||
       record.terrainFixedBase!=sunVsmFixedTerrainBase_||
       (record.terrainFixedBase?!sunVsmFixedTerrainEye(eye):
        !sunVsmSamePoint(eye,{record.terrainMorph[0],record.terrainMorph[1],record.terrainMorph[2]}))){
        rejectSunVsmCasterSource();return false;
    }
    return sunVsmCasterPages_->roster().add(record);
}

bool Renderer3D::excludeSunVsmCasterSource(float3 lo,float3 hi) {
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return false;
    return sunVsmCasterPages_->roster().exclude({lo,hi});
}

bool Renderer3D::requestSunVsmLighting(uint64_t epoch,uint64_t alphaEpoch,bool split,int pageJobs) {
    if(!dev_||dev_->maxFragmentTextureSlots()<=(split?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot)||
       dev_->maxUniformBytes()<sizeof(SunVsmExtendedFrameUniforms)||
       hwShadowCompare_||mobileGlslBackend(*dev_)||modelMultiDrawEnabled_||gpuAuthoredDrawEnabled_)
        return false;
    if(!vsmBackend(*dev_))return false;
    if(!requestSunVsmCasterPages(epoch,alphaEpoch,split,pageJobs))return false;
    sunVsmColourRequested_=true;sunVsmLightingStats_.requested=true;
    return true;
}

bool Renderer3D::queueSunVsmRoadOverlay(CustomDraw fn){
    if(!fn||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       sunVsmRoadOverlayCount_||modelSubmissionMainEncoded_||
       sunVsmCasterPages_->roster().stats().refusal!=SunVsmCasterRefusal::None)return false;
    custom_.push_back(std::move(fn));++sunVsmRoadOverlayCount_;return true;
}
bool Renderer3D::queueSunVsmGroundOverlay(CustomDraw fn){
    if(!fn||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       sunVsmGroundOverlayCount_||modelSubmissionMainEncoded_||
       sunVsmCasterPages_->roster().stats().refusal!=SunVsmCasterRefusal::None)return false;
    custom_.push_back(std::move(fn));++sunVsmGroundOverlayCount_;return true;
}
void Renderer3D::queueSunVsmGameplayOverlay(CustomDraw fn){
    if(!fn)return;
    if(sunVsmCasterCollecting_&&!modelSubmissionMainEncoded_)++sunVsmGameplayOverlayCount_;
    custom_.push_back(std::move(fn));
}
bool Renderer3D::hasUnqualifiedSunVsmOpaque()const{
    return !customOpaque_.empty()&&(customOpaque_.size()!=1||
        !customOpaque_.front().sunVsmTerrain||!customOpaque_.front().ordinary||
        customOpaque_.front().selected||customOpaque_.front().bind);
}
bool Renderer3D::queueSunVsmTerrainOpaque(CustomDraw fn){
    if(!fn||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       !customOpaque_.empty()||modelSubmissionMainEncoded_)return false;
    const auto& roster=sunVsmCasterPages_->roster();
    if(roster.stats().refusal!=SunVsmCasterRefusal::None||
       std::none_of(roster.draws().begin(),roster.draws().end(),[](const auto& d){
           return d.layout==SunVsmCasterLayout::Terrain;
       }))return false;
    customOpaque_.push_back({std::move(fn),{},{},true});return true;
}

bool Renderer3D::sunVsmColourResourcesCurrent()const {
    if(!sunVsmColourPass_||sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !dev_||!dev_->gpuHealthy()||!geometryMainView_||auxiliaryModelPass_||probeBakePass_||
       quality_!=ShadowQuality::High||!shadowMap_.valid())return false;
    const auto borrowed=currentBorrowedSunVsm();
    if(sunVsmBorrowRequested_?!borrowed:(!sunVsmCasterPages_||!sunVsmReceiverFeedback_))return false;
    const auto b=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(dev_->gpuSubmissionFence());
    const auto& projection=borrowed?borrowed->projection:sunVsmReceiverFeedback_->projection();
    return b.valid()&&b.split()==sunVsmSplitRequested_&&b.frame.spaceRevision==projection.spaceRevision&&
           b.frameFence==sunVsmLightingStats_.bindingFence;
}

bool Renderer3D::prepareSunVsmColour(const gfx::PassDesc& pass,int w,int h) {
    sunVsmColourPass_=false;
    const auto borrowed=currentBorrowedSunVsm();
    if(!sunVsmColourRequested_||(sunVsmBorrowRequested_?!borrowed:(!sunVsmCasterPages_||!sunVsmReceiverFeedback_))||
       !dev_||!post_||quality_!=ShadowQuality::High||!geometryMainView_||auxiliaryModelPass_||
       probeBakePass_||hwShadowCompare_||gpuModelCommandsReady_||!gpuEncodedBatches_.empty()||
       gpuAuthoredDrawEnabled_||modelMultiDrawEnabled_||drawCallDebug_||studioDebugMode_||
       sceneSelectionOutline_||custom_.size()!=sunVsmRoadOverlayCount_+sunVsmGroundOverlayCount_+sunVsmGameplayOverlayCount_||hasUnqualifiedSunVsmOpaque()||!customShadow_.empty()||
       surfaceGBufferRequested_||post_->wantsSurfaceGBuffer()||post_->wantsSpecularGBuffer()||
       post_->opaqueIndirectDiffuseTargetBudget()||
       ((post_->wantsMaterialReceiverPass()||post_->wantsSurfaceReceiverPass())&&!post_->allowsSunVsmMaterialReceivers())||
       post_->temporalShadowResolve()||post_->temporalColorResolve()||
       macroSurfaceRayEnabled_||macroSelectedCommands_.active()||macroOpaqueTilePass_||rtReflectionsFrame_||
       rippleAtlasBinding_||!pass.clearColorEnabled||!pass.clearDepthEnabled||pass.clearDepth!=1.f||
       !pass.colorTarget.valid()||!pass.depthTarget.valid()||w<1||h<1)return false;
    // The existing colour ABI remains unchanged on any failed preflight.
    if(const char* noSample=std::getenv("AIVERSE_SHADOW_SAMPLE");noSample&&*noSample=='0')return false;
    if(const char* waterDebug=std::getenv("AIVERSE_NEREID_DIAGNOSTIC");waterDebug&&*waterDebug)return false;
    gfx::TextureInfo colour{},depth{},atlas{},table{};
    const auto fence=dev_->gpuSubmissionFence();
    const auto b=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(fence);
    if(!b.valid()||!dev_->textureInfo(pass.colorTarget,colour)||!dev_->textureInfo(pass.depthTarget,depth)||
       colour.width!=w||colour.height!=h||depth.width!=w||depth.height!=h||
       colour.sampleCount!=1||depth.sampleCount!=1||depth.format!=gfx::PixelFormat::Depth||
       !depth.depthReplay||(colour.format!=gfx::PixelFormat::RGBA8&&colour.format!=gfx::PixelFormat::RGBA16F)||
       !dev_->textureInfo(b.atlas,atlas)||!dev_->textureInfo(b.table,table)||
       atlas.format!=gfx::PixelFormat::Depth||atlas.width!=b.layout.width()||atlas.height!=b.layout.height()||
       table.format!=gfx::PixelFormat::RGBA8||table.width!=kSunVsmPagesPerLevel||table.height!=kSunVsmPagesPerLevel)
        return false;
    if(b.split()!=sunVsmSplitRequested_)return false;
    if(b.split()){
        if(dev_->maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot||
           !dev_->textureInfo(b.dynamicAtlas,atlas)||!dev_->textureInfo(b.dynamicTable,table)||
           atlas.format!=gfx::PixelFormat::Depth||atlas.width!=b.layout.width()||atlas.height!=b.layout.height()||
           table.format!=gfx::PixelFormat::RGBA8||table.width!=kSunVsmPagesPerLevel||table.height!=kSunVsmPagesPerLevel)
            return false;
    }
    SunVsmSamplingUniforms check;
    const auto& projection=borrowed?borrowed->projection:sunVsmReceiverFeedback_->projection();
    if(!sunVsmPackSampling(b,projection,fence,w,h,
                           clipDepthZeroToOne(),shadowNormalBiasTexels_,check))return false;
    sunVsmLightingStats_.bindingFence=fence;sunVsmLightingStats_.admitted=true;
    sunVsmLightingStats_.borrowedPages=bool(borrowed);
    sunVsmColourPass_=true;return true;
}

bool Renderer3D::bindSunVsmReceiverTextures() {
    if(!sunVsmColourResourcesCurrent())return false;
    const auto borrowed=currentBorrowedSunVsm();
    if(sunVsmBorrowRequested_&&!borrowed)return false;
    const auto b=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(dev_->gpuSubmissionFence());
    dev_->setTexture(kSunVsmAtlasSlot,b.atlas);
    dev_->setTexture(kSunVsmPageTableSlot,b.table);
    if(b.split()){
        dev_->setTexture(kSunVsmDynamicAtlasSlot,b.dynamicAtlas);
        dev_->setTexture(kSunVsmDynamicTableSlot,b.dynamicTable);
    }
    return dev_->gpuHealthy();
}

gfx::PipelineHandle Renderer3D::sunVsmLitPipeline(bool combined,bool waterBlend) {
    if(combined&&waterBlend)return {};
    if(!sunVsmColourResourcesCurrent()||(combined&&!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),true)))return {};
    const size_t mode=(sunVsmSplitRequested_?1:0)+(waterBlend?4:(combined?2:0));
    if(!sunVsmLitAttempted_[mode]){
        sunVsmLitAttempted_[mode]=true;
        std::string vs=shaders::kLitVS,fs=shaders::kLitFS,msl=shaders::kLitMSL;
        if(!(combined?local_vsm_surface_shader::injectCombined(vs,fs,msl,false,sunVsmSplitRequested_):
             sun_vsm_sampling_shader::injectReceiverVariant(vs,fs,msl,false,sunVsmSplitRequested_)))return {};
        gfx::ShaderDesc s;s.glslVertex=vs.c_str();s.glslFragment=fs.c_str();s.msl=msl.c_str();
        s.uniformSlots=combined?4:3;s.textureSlots=(combined?kCombinedVsmLocalSpotSlot:(sunVsmSplitRequested_?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot))+1;
        s.requireLinkedProgram=true;s.label=combined?"combined sun/local VSM lit receiver":"sun VSM lit receiver";
        sunVsmLitShader_[mode]=dev_->createShader(s);
        if(!sunVsmLitShader_[mode].valid())return {};
        gfx::PipelineDesc p;p.shader=sunVsmLitShader_[mode];
        p.attrs[0]={0,gfx::VertexFormat::Float3,0};p.attrs[1]={1,gfx::VertexFormat::Float3,12};
        p.attrs[2]={2,gfx::VertexFormat::UByte4N,24};p.attrCount=3;
        p.stride=sizeof(MeshVertex);p.indexType=gfx::IndexType::UInt32;
        if(waterBlend){p.blend=gfx::BlendMode::Alpha;p.depthWrite=false;}
        p.label=waterBlend?"sun VSM water blend receiver":"sun VSM lit receiver";
        sunVsmLitPipe_[mode]=dev_->createPipeline(p);
    }
    return sunVsmLitPipe_[mode];
}

gfx::PipelineHandle Renderer3D::localVsmSurfaceLitPipeline(){
    if(localVsmSurfaceAttempted_)return localVsmSurfacePipe_;
    localVsmSurfaceAttempted_=true;
    std::string fs=shaders::kLitFS,msl=shaders::kLitMSL;
    if(!local_vsm_surface_shader::injectMesh(fs,msl))return {};
    gfx::ShaderDesc s;s.glslVertex=shaders::kLitVS;s.glslFragment=fs.c_str();s.msl=msl.c_str();
    s.uniformSlots=4;s.textureSlots=kLocalVsmSurfaceSpotSlot+1;
    s.requireLinkedProgram=true;s.label="local VSM 3D mesh receiver";
    localVsmSurfaceShader_=dev_->createShader(s);
    if(!localVsmSurfaceShader_.valid())return {};
    gfx::PipelineDesc p;p.shader=localVsmSurfaceShader_;
    p.attrs[0]={0,gfx::VertexFormat::Float3,0};p.attrs[1]={1,gfx::VertexFormat::Float3,12};
    p.attrs[2]={2,gfx::VertexFormat::UByte4N,24};p.attrCount=3;
    p.stride=sizeof(MeshVertex);p.indexType=gfx::IndexType::UInt32;
    p.label="local VSM 3D mesh receiver";
    localVsmSurfacePipe_=dev_->createPipeline(p);return localVsmSurfacePipe_;
}
void Renderer3D::collectSunVsmImmediateCasters(SunVsmCasterRoster& roster){
    // The unversioned custom shadow callbacks can submit arbitrary depth;
    // never publish a partial shadow map if they are present.
    if(!customShadow_.empty()||hasUnqualifiedSunVsmOpaque())
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);
    for(const auto& it:items_){
        if(roster.stats().refusal!=SunVsmCasterRefusal::None)break;
        if(it.sunVsmExplicitGroundCaster||it.flags&(kDrawNoCastShadow|kDrawUnlit))continue;
        if(!std::isfinite(it.color.w)){roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);break;}
        if(it.color.w<.99f)continue;
        if(!it.mesh||it.flags&(kDrawWaterSurface|kDrawNereidCascade)){
            roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);break;
        }
        if(!it.mesh->indexCount)continue;
        SunVsmCasterDraw record;
        record.vertex=it.mesh->vb;record.index=it.mesh->ib;record.indexCount=it.mesh->indexCount;
        record.layout=SunVsmCasterLayout::Mesh;
        record.geometryRevision=record.materialRevision=sunVsmCasterEpoch_;
        record.staticCaster=(it.flags&kDrawStatic)!=0;
        gfx::BufferInfo ib{},vb{};
        if(!dev_->bufferInfo(record.index,ib)||!dev_->bufferInfo(record.vertex,vb)||
           uint64_t(record.indexCount)*sizeof(uint32_t)>ib.logicalBytes||vb.logicalBytes<sizeof(MeshVertex)||
           !sunVsmSetCasterTransform(record,it.model,it.mesh->boundsMin,it.mesh->boundsMax)){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
        }
        if(!roster.add(std::move(record)))break;
    }
}
void Renderer3D::renderSunVsmCasterPages() {
    // No writes/suspension of the primary owner during read-only camera
    // replay. A rejected lease simply leaves conventional receivers active.
    if(sunVsmBorrowRequested_){
        if(localVsmCasterPages_)localVsmCasterPages_->suspend();
        if(sunVsmBorrowChecked_){
            sunVsmLightingStats_.borrowCohortChecked=true;
            const auto publication=sunVsmBorrowed_.lock();
            if(dev_&&publication&&sunVsmCasterPages_&&!sunVsmAudienceChanged_&&
               !modelLodEnabled_&&!modelMultiDrawEnabled_&&!gpuAuthoredDrawEnabled_&&
               publication->readable(*dev_,sunVsmAudience_,sunVsmBorrowOwner_,sunVsmBorrowEpoch_)){
                auto& roster=sunVsmCasterPages_->roster();
                collectSunVsmImmediateCasters(roster);
                const auto started=std::chrono::steady_clock::now();
                const auto result=publication->cohort.compare(roster,dev_->gpuSubmissionFence());
                sunVsmLightingStats_.borrowCohortCompareUs=
                    std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-started).count();
                sunVsmLightingStats_.borrowCohortResult=uint8_t(result);
                sunVsmLightingStats_.borrowCohortRecords=publication->cohort.drawCount();
                sunVsmLightingStats_.borrowCohortExclusions=publication->cohort.exclusionCount();
                sunVsmLightingStats_.borrowCohortCpuBytes=publication->cohort.recordStorageBytes();
                sunVsmBorrowMatched_=result==SunVsmCohortComparison::Match;
            }
            sunVsmLightingStats_.borrowCohortMatched=sunVsmBorrowMatched_;
        }
        return;
    }
    if(!sunVsmCasterPages_)return;
    if(sunVsmSecondaryFeedbackPrepared_&&!sunVsmCasterRequested_&&!localVsmCasterRequested_&&
       dev_&&sunVsmCasterPages_->sameFenceOwner(*dev_)){
        if(localVsmCasterPages_)localVsmCasterPages_->suspend();
        sunVsmLightingStats_.secondaryFeedbackPreservedPrimary=true;
        return;
    }
    const bool common=sunVsmCasterRequested_&&geometryMainView_&&!auxiliaryModelPass_&&
        !sunVsmAudienceChanged_&&sunVsmAudience_.unrestricted()&&sunVsmAudience_.layers==visibilityMask_&&
        quality_==ShadowQuality::High;
    const bool directional=common&&!localVsmOnly_&&sunVsmFeedbackPrepared_&&sunVsmReceiverFeedback_&&
        sunVsmFeedbackEpoch_==sunVsmCasterEpoch_&&
        sunVsmReceiverFeedback_->projection().worldEpoch==sunVsmCasterEpoch_&&
        sunVsmReceiverFeedback_->projection().audience==sunVsmAudience_;
    const bool local=common&&localVsmCasterRequested_&&localVsmRegistry_&&
        localVsmFeedbackEpoch_==sunVsmCasterEpoch_&&
        ((localVsmLumaSources_||localVsmSurfaceRequested_)?(localVsmFeedbackPrepared_&&localVsmFeedback_):localVsmGroundPrepared_);
    if(!local&&localVsmCasterPages_)localVsmCasterPages_->suspend();
    if(!directional&&!local){sunVsmCasterPages_->suspend();return;}
    sunVsmCasterRequested_=false;localVsmCasterRequested_=false;
    auto& roster=sunVsmCasterPages_->roster();
    collectSunVsmImmediateCasters(roster);
    // Same production opaque sun-shadow VS and depth bias, specialized
    // only for the existing ModelVertex layout and double-sided material.
    // Do not call ordinary renderModels(0): that queue is camera/LOD culled.
    if(roster.stats().refusal==SunVsmCasterRefusal::None&&!sunVsmCasterPipesAttempted_){
        sunVsmCasterPipesAttempted_=true;
        for(size_t i=0;i<sunVsmRigidModelPipes_.size();++i){
            gfx::PipelineDesc sp;
            sp.shader=shadowShader_;sp.attrs[0]={0,gfx::VertexFormat::Float3,0};
            sp.attrCount=1;sp.stride=sizeof(ModelVertex);sp.indexType=gfx::IndexType::UInt32;
            sp.depthOnly=true;sp.cull=i?gfx::CullMode::None:gfx::CullMode::Back;
            sp.depthBiasConstant=2.f;sp.depthBiasSlope=2.5f;
            sp.label="sun VSM rigid caster";
            sunVsmRigidModelPipes_[i]=dev_->createPipeline(sp);
        }
    }
    if(!shadowPipe_.valid()||!sunVsmRigidModelPipes_[0].valid()||!sunVsmRigidModelPipes_[1].valid())
        roster.refuse(SunVsmCasterRefusal::Pipeline);
    // Even when every requested page is already resident, validate the
    // current certified coverage handles before exposing the old depth.
    for(const auto& record:roster.draws()){
        if(record.layout==SunVsmCasterLayout::Terrain){
            gfx::BufferInfo vb{},ib{};
            if(record.terrainFence!=dev_->gpuSubmissionFence()||
               record.terrainFixedBase!=sunVsmFixedTerrainBase_||
               (record.terrainFixedBase?!sunVsmFixedTerrainEye(cam_.eye()):
                !sunVsmSamePoint(cam_.eye(),{record.terrainMorph[0],record.terrainMorph[1],record.terrainMorph[2]}))||
               !dev_->bufferInfo(record.vertex,vb)||!dev_->bufferInfo(record.index,ib)||
               uint64_t(record.terrainVertexCount)*kSunVsmTerrainVertexStride>vb.logicalBytes||
               uint64_t(record.indexCount)*sizeof(uint32_t)>ib.logicalBytes){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
            if(!sunVsmTerrainAttempted_){
                sunVsmTerrainAttempted_=true;
                gfx::ShaderDesc sd;
                sd.glslVertex=sun_vsm_terrain_shader::vs;sd.glslFragment=sun_vsm_terrain_shader::fs;
                sd.msl=sun_vsm_terrain_shader::msl;sd.uniformSlots=1;sd.label="VSM terrain CDLOD depth";
                sunVsmTerrainShader_=dev_->createShader(sd);
                if(sunVsmTerrainShader_.valid()){
                    gfx::PipelineDesc p;
                    p.shader=sunVsmTerrainShader_;
                    p.attrs[0]={0,gfx::VertexFormat::Float3,0};
                    p.attrs[1]={1,gfx::VertexFormat::Float2,kSunVsmTerrainMorphOffset};
                    p.attrCount=2;p.stride=kSunVsmTerrainVertexStride;p.indexType=gfx::IndexType::UInt32;
                    p.depthOnly=true;p.cull=gfx::CullMode::None;
                    p.depthBiasConstant=2.f;p.depthBiasSlope=2.5f;p.label="VSM terrain CDLOD depth";
                    sunVsmTerrainPipe_=dev_->createPipeline(p);
                }
            }
            if(!sunVsmTerrainPipe_.valid()){roster.refuse(SunVsmCasterRefusal::Pipeline);break;}
        }
        if(record.vertexStreamRevision){
            gfx::BufferInfo vb{},ib{};
            if(!dev_->bufferInfo(record.vertex,vb)||!dev_->bufferInfo(record.index,ib)||
               uint64_t(record.vertexStreamCount)*sizeof(ModelVertex)>vb.logicalBytes||
               (uint64_t(record.firstIndex)+record.indexCount)*sizeof(uint32_t)>ib.logicalBytes){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
        }
        if(record.animation&&record.animation->windRig){
            const auto& a=*record.animation;
            for(size_t i=0;i<2;++i){
                gfx::TextureInfo info{};
                if(!dev_->textureInfo(a.windTextures[i],info)||info.format!=gfx::PixelFormat::RGBA8||
                   info.sampleCount!=1||info.width!=wind::kTextureWidth||info.height!=a.windHeights[i]){
                    roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
                }
            }
        }
        if(record.animation&&record.animation->baked){
            gfx::TextureInfo info{};const auto& a=*record.animation;
            if(!dev_->textureInfo(a.bakedTexture,info)||info.format!=gfx::PixelFormat::RGBA32F||
               info.sampleCount!=1||info.width!=int(a.bakedJoints*3)||info.height!=int(a.bakedRows)){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
        }
        if(record.animation&&record.animation->morph){
            gfx::TextureInfo info{};const auto& a=*record.animation;
            if(!dev_->textureInfo(a.morphTexture,info)||info.format!=gfx::PixelFormat::RGBA32F||
               info.sampleCount!=1||info.width!=int(a.weights[132])||info.height<=0||
               uint64_t(a.weights[128])+uint64_t(a.weights[130])*uint64_t(a.weights[131])*2>
                    uint64_t(info.width)*uint64_t(info.height)){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
        }
        if(!record.alphaEpoch)continue;
        gfx::TextureInfo info{};
        if(record.alphaEpoch!=sunVsmAlphaEpoch_||!dev_->textureInfo(record.alphaBase,info)||
           info.sampleCount!=1||info.format==gfx::PixelFormat::Depth||(record.alphaCoverage.valid()&&
           (!dev_->textureInfo(record.alphaCoverage,info)||info.sampleCount!=1||info.format!=gfx::PixelFormat::R8))){
            roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);break;
        }
    }
    if(!(diagnosticModelPassMask_&1u))roster.refuse(SunVsmCasterRefusal::Incomplete);
    const auto encode=[&](const SunVsmCasterDraw& record,const mat4& pageMatrix){
            if(record.layout==SunVsmCasterLayout::Terrain){
                if(!dev_->setPipelineChecked(sunVsmTerrainPipe_))return false;
                std::array<float,24> u{};
                std::copy(pageMatrix.m,pageMatrix.m+16,u.begin());
                std::copy_n(record.terrainMorph.begin(),3,u.begin()+16);
                u[20]=record.terrainMorph[3];u[21]=record.terrainMorph[4];
                dev_->setUniforms(0,u.data(),sizeof u);
                dev_->setVertexBuffer(record.vertex);dev_->setIndexBuffer(record.index);
                return dev_->drawIndexedChecked(record.indexCount,0,0,1,true)&&dev_->gpuHealthy();
            }
            const auto pipe=record.animation?record.animationPipeline:record.alphaEpoch?record.alphaPipeline:
                record.layout==SunVsmCasterLayout::Mesh?shadowPipe_:
                sunVsmRigidModelPipes_[record.doubleSided?1:0];
            if(!dev_->setPipelineChecked(pipe))return false;
            // Bind the existing shadow shader ABI without changing the
            // renderer's conventional near/far matrices or render counters.
            FrameUniforms frame{};
            std::memcpy(frame.lightViewProj,pageMatrix.m,sizeof frame.lightViewProj);
            dev_->setUniforms(1,&frame,sizeof frame);
            if(record.animation){
                // Existing animated model shadow vertex shader, plus the
                // same certified material coverage used by rigid masks.
                // Opaque draws retain a zero U2 for unused UV output.
                std::array<float,36> instance{};
                std::copy(record.world.begin(),record.world.end(),instance.begin());
                instance[16]=instance[17]=instance[18]=instance[19]=instance[32]=1.f;
                const std::array<float,40> material{};
                const auto& a=*record.animation;
                if(a.baked)std::copy(a.bakedSample.begin(),a.bakedSample.end(),instance.begin()+28);
                if(a.windRig||a.canopyWind)
                    std::copy(a.windParameters.begin(),a.windParameters.end(),instance.begin()+28);
                if(a.windRig){
                    dev_->setTexture(13,a.windTextures[0]);dev_->setTexture(14,a.windTextures[1]);
                }
                dev_->setUniforms(0,instance.data(),sizeof instance);
                dev_->setUniforms(2,record.alphaEpoch?record.alphaU2.data():material.data(),sizeof material);
                if(record.alphaEpoch){
                    dev_->setTexture(1,record.alphaBase);
                    if(record.alphaCoverage.valid())dev_->setTexture(15,record.alphaCoverage);
                }
                if(a.skin)dev_->setUniforms(3,a.joints.data(),sizeof a.joints);
                if(a.baked){
                    dev_->setUniforms(3,a.bakedPalette.data(),sizeof a.bakedPalette);
                    dev_->setTexture(7,a.bakedTexture);
                }
                if(a.morph){
                    dev_->setUniforms(4,a.weights.data(),sizeof a.weights);
                    dev_->setTexture(8,a.morphTexture);
                }
            }else if(record.alphaEpoch){
                // Ordinary single-instance model shadow ABI: MU0, MU2,
                // base alpha and optional R8 coverage. No camera/LOD replay.
                gfx::TextureInfo info{};
                if(record.alphaEpoch!=sunVsmAlphaEpoch_||!dev_->textureInfo(record.alphaBase,info)||
                   (record.alphaCoverage.valid()&&!dev_->textureInfo(record.alphaCoverage,info)))return false;
                std::array<float,36> instance{};
                std::copy(record.world.begin(),record.world.end(),instance.begin());
                instance[16]=instance[17]=instance[18]=instance[19]=instance[32]=1.f;
                dev_->setUniforms(0,instance.data(),sizeof instance);
                dev_->setUniforms(2,record.alphaU2.data(),sizeof record.alphaU2);
                dev_->setTexture(1,record.alphaBase);
                if(record.alphaCoverage.valid())dev_->setTexture(15,record.alphaCoverage);
            }else{
                DrawUniforms u{};
                std::copy(record.world.begin(),record.world.end(),u.model);
                dev_->setUniforms(0,&u,sizeof u);
            }
            dev_->setVertexBuffer(record.vertex);dev_->setIndexBuffer(record.index);
            return dev_->drawIndexedChecked(record.indexCount,record.firstIndex,
                       int32_t(record.baseVertex),1,true)&&dev_->gpuHealthy();
        };
    const SunVsmInstanceDraw encodeInstances=[&](std::span<const SunVsmCasterDraw* const> members,
            const mat4& pageMatrix){
        if(members.size()<2||members.size()>instanceLimit_||
           instanceLimit_>SunVsmPageAnimationBatch::capacity||!members.front())return false;
        const auto& first=*members.front();
        if(!sunVsmBatchableAnimation(first))return false;
        for(const auto* member:members)
            if(!member||!sunVsmCompatibleAnimationBatch(first,*member))return false;
        // A missing optional PSO was already routed to singles by the
        // page batcher. A checked binding/encode failure refuses this tile;
        // never retry an attempted GPU submission into the same page.
        if(!dev_->setPipelineChecked(first.animationInstancedPipeline))return false;
        FrameUniforms frame{};
        std::memcpy(frame.lightViewProj,pageMatrix.m,sizeof frame.lightViewProj);
        dev_->setUniforms(1,&frame,sizeof frame);
        std::array<float,SunVsmPageAnimationBatch::capacity*36> rows{};
        for(size_t i=0;i<members.size();++i){
            const auto& record=*members[i];const auto& a=*record.animation;
            auto* row=rows.data()+i*36;
            std::copy(record.world.begin(),record.world.end(),row);
            row[16]=row[17]=row[18]=row[19]=row[32]=1.f;
            const auto& anim=a.baked?a.bakedSample:a.windParameters;
            std::copy(anim.begin(),anim.end(),row+28);
        }
        dev_->setUniforms(0,rows.data(),size_t(instanceLimit_)*36*sizeof(float));
        const std::array<float,40> material{};
        dev_->setUniforms(2,first.alphaEpoch?first.alphaU2.data():material.data(),sizeof material);
        if(first.alphaEpoch){
            dev_->setTexture(1,first.alphaBase);
            if(first.alphaCoverage.valid())dev_->setTexture(15,first.alphaCoverage);
        }
        const auto& a=*first.animation;
        if(a.baked){
            dev_->setUniforms(3,a.bakedPalette.data(),sizeof a.bakedPalette);
            dev_->setTexture(7,a.bakedTexture);
        }else{
            dev_->setTexture(13,a.windTextures[0]);dev_->setTexture(14,a.windTextures[1]);
        }
        dev_->setVertexBuffer(first.vertex);dev_->setIndexBuffer(first.index);
        return dev_->drawIndexedChecked(first.indexCount,first.firstIndex,int32_t(first.baseVertex),
            uint32_t(members.size()),true)&&dev_->gpuHealthy();
    };
    const auto fence=dev_->gpuSubmissionFence();
    const auto total=size_t(sunVsmPageJobs_);
    std::vector<LocalShadowRequest> groundRequests;
    std::span<const LocalShadowRequest> localRequests;
    if(local){
        if(localVsmLumaSources_||localVsmSurfaceRequested_)localRequests=localVsmFeedback_->requests();
        else if(lights.localVsmGroundRequests(localVsmRegistry_->projections(),groundRequests))
            localRequests=groundRequests;
    }
    const bool localDemand=local&&!localRequests.empty();
    const auto directionalBudget=virtualShadowDirectionalQuota(total,directional,localDemand,fence);
    size_t spent=0;
    if(directional){
        const auto& feedback=*sunVsmReceiverFeedback_;
        auto requests=feedback.requests();
        std::vector<SunVsmRequest> merged;
        if(sunVsmSecondaryDemand_){
            SunVsmMultiViewStats demandStats;
            if(sunVsmMergeViewDemand(feedback.projection(),feedback.frame(),requests,
                    *sunVsmSecondaryDemand_,fence,merged,demandStats))requests=merged;
            sunVsmLightingStats_.secondaryDemandViews=demandStats.acceptedViews;
            sunVsmLightingStats_.secondaryDemandRejected=demandStats.rejectedViews;
            sunVsmLightingStats_.secondaryDemandOutside=demandStats.outsideRequests;
            sunVsmLightingStats_.secondaryDemandDuplicates=demandStats.duplicateRequests;
            sunVsmLightingStats_.secondaryDemandOmitted=demandStats.omittedRequests;
        }
        sunVsmCasterPages_->update(*dev_,feedback.projection(),feedback.frame(),
            {sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},requests,true,
            encode,sunVsmSplitRequested_,int(directionalBudget),encodeInstances,instanceLimit_);
        const auto& st=sunVsmCasterPages_->stats();
        if(st.depth.frameFence==fence)spent+=st.depth.jobsScheduled;
        if(sunVsmSplitRequested_&&st.dynamicDepth.frameFence==fence)spent+=st.dynamicDepth.jobsScheduled;
    }
    if(local){
        if(!localVsmCasterPages_)localVsmCasterPages_=std::make_shared<LocalVsmCasterPages>(vsmLocalPhysicalPages_);
        localVsmCasterPages_->update(*dev_,localVsmRegistry_->projections(),
            roster.draws(),roster.excludedWorldBounds(),
            {sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},sunVsmCasterEpoch_,
            localRequests,sunVsmRemainingPageBudget(total,spent),
            roster.stats().refusal==SunVsmCasterRefusal::None&&(!directional||roster.stats().complete),encode,encodeInstances,instanceLimit_);
    }
    if(!directional)sunVsmCasterPages_->suspend();
}

void Renderer3D::renderFarSunShadow() {
    if (!farShadowActive_ || !farRenderThisFrame_ || !farShadowMap_.valid() ||
        quality_ == ShadowQuality::Off || quality_ == ShadowQuality::Low) return;
    const mat4 savedLVP = lightViewProj_;
    const bool savedAux = auxiliaryModelPass_;
    lightViewProj_ = farLightViewProj_;
    geometryShadowSize_ = farShadowSize_;
    farShadowPass_ = true;
    gfx::PassDesc sp;
    sp.depthTarget = farShadowMap_;
    sp.clearColorEnabled = false;
    sp.clearDepthEnabled = true;
    dev_->beginPass(sp);
    dev_->setViewport({0, 0, farShadowSize_, farShadowSize_});
    dev_->setPipeline(shadowPipe_);
    uploadFrameUniforms(true);
    for (auto& it : items_) {
        if (it.flags & (kDrawNoCastShadow | kDrawUnlit) || it.color.w < 0.99f) continue;
        DrawUniforms u{};
        std::memcpy(u.model, it.model.m, sizeof u.model);
        dev_->setUniforms(0, &u, sizeof u);
        dev_->setVertexBuffer(it.mesh->vb);
        dev_->setIndexBuffer(it.mesh->ib);
        dev_->drawIndexed(it.mesh->indexCount);
        ++drawCalls_;
    }
    auxiliaryModelPass_ = true;   // per-item re-cull against the far frustum, no Strata sun packets
    renderModels(0);
    auxiliaryModelPass_ = savedAux;
    dev_->endPass();
    farShadowPass_ = false;
    lightViewProj_ = savedLVP;
    geometryShadowSize_ = shadowSize_;
    farSampleViewProj_ = farLightViewProj_;
    farSampleTexel_ = farShadowTexelWorld_;
    farSampleDepthRange_ = farShadowDepthRange_;
    farSampleSunDir_ = normalize(lighting.sunDir);
    farSampleValid_ = true;
    farFramesSince_ = 0;
}

bool Renderer3D::addSunVsmGroundMesh(const SunVsmCasterDraw& record){
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return false;
    gfx::BufferInfo vb{},ib{};
    if(!dev_||!geometryMainView_||auxiliaryModelPass_||!record.valid()||
       record.layout!=SunVsmCasterLayout::Mesh||record.staticCaster||
       !record.sourceGeneration||record.firstIndex||record.baseVertex||
       !dev_->bufferInfo(record.vertex,vb)||!dev_->bufferInfo(record.index,ib)||
       vb.logicalBytes<sizeof(MeshVertex)||
       uint64_t(record.indexCount)*sizeof(uint32_t)>ib.logicalBytes){
        rejectSunVsmCasterSource();return false;
    }
    return sunVsmCasterPages_->roster().add(record);
}
void Renderer3D::drawSunVsmGroundRock(const Mesh& mesh){
    // Retain original conventional caster flags, colour and camera tap.
    // Only the VSM roster skips this duplicate of the all-chunk record.
    drawMeshSnapshot(mesh,mat4{},{1,1,1,1},0,.12f);
    items_.back().sunVsmExplicitGroundCaster=true;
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
                            color,flags,specular,emissive});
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

void Renderer3D::drawSelectionMesh(const Mesh& mesh, const mat4& model,
                                   float4 tint, float4 selection) {
    // The plain Mesh tap lacks the mask/outline state; capture only the
    // complete specialized selection command, not a duplicate base mesh.
    const bool previous=suppressGeometryTap_;
    suppressGeometryTap_=true;
    try {drawMesh(mesh,model,tint);}catch(...){
        suppressGeometryTap_=previous;throw;
    }
    suppressGeometryTap_=previous;
    if (!items_.empty()) items_.back().selection = selection;
    if(geometryPacketTap_ && !suppressGeometryTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Selection;
        packet.mesh=&mesh;packet.world=model;packet.tint=tint;
        packet.selection=selection;
        geometryPacketTap_(packet);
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

static float shadowTapOverride() {
    static const float tapsOverride = [] { const char* e = std::getenv("AIVERSE_SHADOW_TAPS"); return e ? float(std::atof(e)) : 0.0f; }();
    return tapsOverride;
}

bool Renderer3D::mobileSingleCompare() const {
    return dev_ && mobileGlslBackend(*dev_) &&
        mobileShadowFilter_ && quality_ == ShadowQuality::Low &&
        !(shadowTapOverride() > 0.f) && !lights.hasStaticLightGrid();
}

void Renderer3D::uploadFrameUniforms(bool forShadow,CustomSunFrame* snapshot) {
    FrameUniforms f{};
    std::memcpy(f.viewProj, viewProj_.m, sizeof f.viewProj);
    std::memcpy(f.lightViewProj, lightViewProj_.m, sizeof f.lightViewProj);
    std::memcpy(f.invViewProj, invViewProj_.m, sizeof f.invViewProj);
    put3(f.sunDir, normalize(lighting.sunDir), lighting.sunIntensity);
    // trace tier: terrain shadows march the height field; SSR when the scene targets are bound this frame
    if (traceActive() && !forShadow) {
        const HeightField& h = heightField_;
        f.trace0[0] = h.originX; f.trace0[1] = h.originZ;
        f.trace0[2] = 1.0f / std::max(h.extentX, 1e-3f); f.trace0[3] = 1.0f / std::max(h.extentZ, 1e-3f);
        f.trace1[0] = h.heightMin; f.trace1[1] = h.heightRange;
        f.trace1[2] = std::max(lighting.terrainShadowDistance, 2.0f);
        f.trace1[3] = std::max(lighting.terrainShadowSoftness, 0.005f);
    }
    // .25 = captured opaque depth/colour for NEREID optics only;
    // 1/2 additionally permit the existing water/model SSR ray march.
    put3(f.trace2, camFwd_, ssrThisFrame_ && !forShadow ?
         (traceActive() ? (modelReflections() ? 2.0f : 1.0f) : 0.25f) : 0.0f);
    f.trace3[0] = ssrFrameDistance_;     // SSR march distance (world)
    f.trace3[1] = ssrFrameThickness_;    // thickness: a ray passing further behind a surface is a miss (thin objects)
    // equal screen steps (+6 bisections); the fraction carries the per-frame SSR ray-offset seed (1/64 units)
    // when a temporal colour resolve averages it, else 0 (static pattern: no shimmer without history)
    f.trace3[2] = float(ssrFrameSteps_) +
        (post_ && post_->temporalColorResolve() ? float(ssrFrameSeed_++ % 64u) / 64.0f : 0.0f);
    f.trace3[3] = 0.08f;    // terrain shadow ray bias above the receiver (avoids self-shadowing on slopes)
    put3(f.sunColor, lighting.sunColor, 1);
    put3(f.skyColor, lighting.skyColor, lighting.tonemap ? 1.0f : 0.0f);   // w: tonemap switch of the lit shaders
    put3(f.groundColor, lighting.groundColor, lighting.srgbModels ? 2.0f : 1.0f);   // w: model output encoding (2 = sRGB)
    put3(f.fog, lighting.fogColor, lighting.fogDensity);
    put3(f.camPos, camPos_, graphTime_);
    const bool zeroToOne = dev_->info().clipDepthZeroToOne;
    f.shadow[0] = dev_->info().renderTargetFlipY ? 1.0f : 0.0f;
    f.shadow[1] = zeroToOne ? 1.0f : 0.5f;
    f.shadow[2] = zeroToOne ? 0.0f : 0.5f;
    f.shadow[3] = 1.0f / float(std::max(shadowSize_, 16));
    // More PCF samples preserve fine shadow silhouettes in wide penumbrae.
    // Low stays at four taps; medium/high retain the nine-sample blocker search.
    f.quality[0] = quality_ == ShadowQuality::High ? 24.0f : quality_ == ShadowQuality::Medium ? 12.0f : 4.0f;
    bool filterCapped = false;
    {
        // Maximum search/filter radius; PCSS can narrow contacts to half a texel.
        float radiusWorld = std::max(lighting.shadowSoftness, shadowTexelWorld_ * 1.5f);
        if (shadowMaxFilterTexels_ > 0.0f && radiusWorld > shadowTexelWorld_ * shadowMaxFilterTexels_) {
            radiusWorld = shadowTexelWorld_ * shadowMaxFilterTexels_;
            filterCapped = true;
        }
        // Low (4 fixed taps): a wide radius would show 4 offset copies, keep it around two texels
        if (quality_ == ShadowQuality::Low) radiusWorld = std::min(radiusWorld, shadowTexelWorld_ * 2.0f);
        f.quality[2] = radiusWorld / std::max(shadowExtent_, .01f);
        // Keep receiver displacement tied to resolution, not penumbra width: thin folds must not detach.
        f.quality[3] = shadowTexelWorld_ * shadowNormalBiasTexels_;
    }
    // Fractional tap count encodes temporal PCSS sampling without changing U1 layout.
    // This flag is active only for the HDR ScreenLighting TAA path; static PCF stays stable elsewhere.
    if (!forShadow && quality_ >= ShadowQuality::Medium && post_ && post_->temporalShadowResolve())
        f.quality[0] += 0.5f;
    else if (mobileShadowFilter_ && quality_ >= ShadowQuality::Medium)
        f.quality[0] = (quality_ == ShadowQuality::High ? 12.0f : 8.0f) + 0.75f;   // Shaders.h: fixed disk
    else if (mobileShadowFilter_ && quality_ == ShadowQuality::Low)
        f.quality[0] = 1.0f;   // one bilinear compare: Adreno 610 at 720p 65 -> 50 ms a frame against 4 taps
    const float tapsOverride = shadowTapOverride();
    if (tapsOverride > 0) f.quality[0] = tapsOverride;   // testing: 1 = one bilinear compare, 4 = fixed 4 taps, 8.75 = fixed 8-tap disk
    // A capped few-texel radius is covered by 12 taps (rotated under TAA): 24 cost ~4.5 ms at a soil close-up.
    else if (filterCapped && f.quality[0] > 12.0f) f.quality[0] = 12.0f + (f.quality[0] - std::floor(f.quality[0]));
    f.quality[1] = quality_ == ShadowQuality::Off || forShadow ? 0.0f : lighting.shadowContactHardening ? 2.0f : 1.0f;
    // A capped radius of a few texels leaves PCSS nothing to vary: skip its 9-tap blocker search
    // (36 raw depth fetches on a magnified receiver) and filter the fixed disk.
    if (filterCapped && f.quality[1] > 1.5f) f.quality[1] = 1.0f;
    // Active reflection probes (count 0 while the probes themselves are captured: one bounce, no feedback).
    if (!forShadow && !probeBakePass_) std::memcpy(f.reflectionProbe, probeUniforms_.data(), sizeof f.reflectionProbe);
    {   // far sun cascade: x on, y depth bias, z filter radius (far uv), w normal offset (world)
        std::memcpy(f.sunFarViewProj, farSampleViewProj_.m, sizeof f.sunFarViewProj);
        const bool far = farShadowActive_ && farSampleValid_ && !forShadow && !probeBakePass_ &&
                         quality_ != ShadowQuality::Off && quality_ != ShadowQuality::Low && f.quality[1] > 0.0f;
        const float texel = farSampleTexel_, extent = texel * float(std::max(farShadowSize_, 1));
        f.sunFar[0] = far ? 1.0f : 0.0f;
        f.sunFar[1] = 1.5f * texel / farSampleDepthRange_;
        f.sunFar[2] = std::clamp(lighting.shadowSoftness, texel * 1.5f, texel * 3.0f) / std::max(extent, 1.0f);
        f.sunFar[3] = texel * 1.5f;
    }
    static const bool noSample = [] { const char* e = std::getenv("AIVERSE_SHADOW_SAMPLE"); return e && *e == '0'; }();
    if (noSample) f.quality[1] = 0.0f;   // testing: the shadow pass runs, the lit shaders do not read it
    bool extended=false;
    if(!forShadow&&!snapshot&&sunVsmColourResourcesCurrent()){
        SunVsmExtendedFrameUniforms packet{};
        packet.base=f;
        const auto borrowed=currentBorrowedSunVsm();
        const auto binding=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(dev_->gpuSubmissionFence());
        const auto& projection=borrowed?borrowed->projection:sunVsmReceiverFeedback_->projection();
        if(sunVsmPackSampling(binding,projection,binding.frameFence,
                              sceneW_,sceneH_,zeroToOne,shadowNormalBiasTexels_,packet.vsm)){
            if(noSample)packet.vsm.depthRange.w=0;
            dev_->setUniforms(1,&packet,sizeof packet);extended=true;
        }else closeSunVsmColour();
    }
    if(!extended)dev_->setUniforms(1, &f, sizeof f);
    if(snapshot) {
        static_assert(sizeof f<=4096);
        std::memcpy(snapshot->bytes.data(),&f,sizeof f);
        snapshot->size=sizeof f;snapshot->fence=dev_->gpuSubmissionFence();
        snapshot->shadow=shadowMap_;snapshot->hardwareCompare=hwShadowCompare_;
    }
}

bool Renderer3D::rebindCustomSunFrame(const CustomSunFrame& snapshot) {
    if(!dev_||!macroTileActiveViewEpoch_||!snapshot.fence||
       snapshot.fence!=dev_->gpuSubmissionFence()||snapshot.size!=sizeof(FrameUniforms)||
       snapshot.shadow!=shadowMap_||snapshot.hardwareCompare!=hwShadowCompare_||
       !dev_->gpuHealthy())return false;
    dev_->setUniforms(1,snapshot.bytes.data(),snapshot.size);
    bindShadowMap(0);
    return dev_->gpuHealthy();
}

void Renderer3D::bindShadowMap(int slot) {
    // Far cascade slot: always bound on devices that have it (the near map stands in while the
    // cascade is off; the shaders read it only when U1.sunFar.x is set).
    if (shadowMap_.valid() && dev_->maxFragmentTextureSlots() > kSunFarShadowSlot)
        dev_->setTexture(kSunFarShadowSlot, farShadowMap_.valid() ? farShadowMap_ : shadowMap_);
    if (!hwShadowCompare_ || !shadowMap_.valid()) { dev_->setTexture(slot, shadowMap_); return; }
    if (!shadowCompareSampler_.valid()) {
        gfx::SamplerDesc sd;
        sd.minFilter = sd.magFilter = gfx::Filter::Linear;   // hardware 2x2 PCF
        sd.mipFilter = gfx::SamplerMipFilter::None;
        sd.compare = true;
        sd.comparison = gfx::CompareFunction::LessEqual;      // lit when the receiver depth <= the stored depth
        shadowCompareSampler_ = dev_->createSampler(sd);
    }
    if (shadowCompareViewFor_ != shadowMap_.id) {
        if (shadowCompareView_.valid()) dev_->destroyTextureView(shadowCompareView_);
        gfx::TextureViewDesc vd;
        vd.aspect = gfx::TextureAspect::Depth;
        shadowCompareView_ = dev_->createTextureView(shadowMap_, vd);
        shadowCompareViewFor_ = shadowMap_.id;
    }
    if (!shadowCompareView_.valid() || !shadowCompareSampler_.valid() ||
        !dev_->bindTextureView(slot, shadowCompareView_, shadowCompareSampler_))
        dev_->setTexture(slot, shadowMap_);   // no compare view: shadows read wrong for this frame, never crash
}

void Renderer3D::bindLitFrame() {
    uploadFrameUniforms(false);
    bindShadowMap(0);
    lights.bind();
}

void Renderer3D::bindTraceTextures() {
    bindTrace(3);
    bindSceneTextures(4, 5);
}

Renderer3D::ResidentMemoryStats Renderer3D::residentMemoryStats() const {
    ResidentMemoryStats out;
    if (!dev_) return out;
    std::set<uint32_t> seenTextures, seenBuffers;
    auto bytesOfTexture=[](const gfx::TextureInfo& info) -> uint64_t {
        if (info.width<=0 || info.height<=0) return 0;
        uint64_t bpp=0;
        switch (info.format) {
        case gfx::PixelFormat::RGBA16F: bpp=8; break;
        case gfx::PixelFormat::RGBA32F: bpp=16; break;
        case gfx::PixelFormat::R8: bpp=1; break;
        case gfx::PixelFormat::RGBA8:
        case gfx::PixelFormat::RGBA8_sRGB:
        case gfx::PixelFormat::Depth: bpp=4; break;
        default: break; // block-compressed formats need exact mip metadata
        }
        return uint64_t(info.width)*uint64_t(info.height)*bpp;
    };
    auto addTexture=[&](gfx::TextureHandle h,uint64_t* category) {
        if (!h.valid() || !seenTextures.insert(h.id).second) return;
        ++out.liveTextures;
        gfx::TextureInfo info{};
        if (!dev_->textureInfo(h,info) || info.width<=0 || info.height<=0) {
            ++out.unknownTextures; return;
        }
        const uint64_t bytes=bytesOfTexture(info);
        if (!bytes) { ++out.unknownTextures;return; }
        out.liveTextureKnownBytes+=bytes;
        if (category) *category+=bytes;
    };
    auto addBuffer=[&](gfx::BufferHandle h) {
        if (!h.valid() || !seenBuffers.insert(h.id).second) return;
        ++out.liveBuffers;
        gfx::BufferInfo info{};
        if (!dev_->bufferInfo(h,info) || !info.logicalBytes) {
            ++out.unknownBuffers;return;
        }
        out.liveBufferKnownBytes+=uint64_t(info.logicalBytes);
        if (info.versions>1) ++out.multiVersionBuffers;
    };
    // Renderer-owned scene/render targets (NOT shared by Prisma).
    addTexture(shadowMap_,nullptr);
    addTexture(sceneSelectionMask_,nullptr);
    addTexture(surfaceGBuffer_,nullptr);   // only while a surface G-buffer is requested
    for (const auto& t : specularGBuffer_) addTexture(t,nullptr);   // RT reflections only
    addTexture(indirectDiffuseGBuffer_,nullptr);
    addTexture(indirectDiffuseOutput_,nullptr);addTexture(aoReplaySurface_,nullptr);
    addTexture(aoMotionIdentity_,nullptr);
    addTexture(dummyDepth_,nullptr);
    addTexture(dummyHeight_,nullptr);
    addTexture(white_,nullptr);
    addTexture(black_,nullptr);
    addTexture(flatNormal_,nullptr);
    for (const auto& size : sceneTargets_) {
        addTexture(size.color,&out.sceneCaptureKnownBytes);
        addTexture(size.depth,&out.sceneCaptureKnownBytes);
    }
    // Aliases of sceneTargets_ are intentionally NOT counted again:
    // sceneColor_ and sceneDepth_ reference handles in that cache.
    // Motion targets and reactive masks are private to one view.
    for (const auto& [viewId, view] : objectMotionViews_) {
        (void)viewId;
        addTexture(view.target,&out.objectMotionKnownBytes);
        addTexture(view.depth,&out.objectMotionKnownBytes);
        addTexture(view.reactive,&out.objectMotionKnownBytes);
    }
    addBuffer(lineVB_);
    addBuffer(triVB_);
    addBuffer(sceneSelectionTriangle_);
    addBuffer(blitVB_);
    addBuffer(indirectCommands_);
    macroTileScratch_.enumerate([&](gfx::TextureHandle h){addTexture(h,nullptr);},
                                [&](gfx::BufferHandle h){addBuffer(h);});
    out.pendingMotionKnownBytes=motionRetirementStats().knownPendingBytes;
    // Add each mutually exclusive owner exactly once. These owners allocate
    // RHI handles directly; they never include external Model/Material
    // textures/buffers and do not borrow Renderer3D's core handles.
    const auto addOwner=[&](const GpuOwnedMemoryStats& owned,
                            uint64_t& category) {
        category=owned.knownBytes();
        out.liveTextureKnownBytes=GpuOwnedMemoryCounter::saturatingAdd(
            out.liveTextureKnownBytes,owned.textureKnownBytes);
        out.liveBufferKnownBytes=GpuOwnedMemoryCounter::saturatingAdd(
            out.liveBufferKnownBytes,owned.bufferKnownBytes);
        out.liveTextures+=owned.textures;
        out.liveBuffers+=owned.buffers;
        out.unknownTextures+=owned.unknownTextures;
        out.unknownBuffers+=owned.unknownBuffers;
        out.multiVersionBuffers+=owned.multiVersionBuffers;
    };
    addOwner(lights.ownedGpuMemoryStats(),out.lightSystemKnownBytes);
    if (persistentUpload_)
        addOwner(persistentUpload_->ownedGpuMemoryStats(),
                 out.persistentUploadKnownBytes);
    addOwner(persistentCull_.ownedGpuMemoryStats(*dev_),
             out.persistentCullKnownBytes);
    uint64_t hiZBytes=0;
    addOwner(gpuHiZ_.memory(*dev_),hiZBytes);
    addOwner(gpuModelCommands_.ownedGpuMemoryStats(*dev_),
             out.gpuAuthoredKnownBytes);
    out.gpuAuthoredKnownBytes=GpuOwnedMemoryCounter::saturatingAdd(out.gpuAuthoredKnownBytes,hiZBytes);
    // Exclusions: external asset Model meshes/textures, geometry upload
    // pools not directly owned by this renderer, transient Metal/GL
    // driver allocations, pipelines/shaders, and PRISMA-owned targets.
    // RHI metadata omits mip/physical alignment: this is a LOWER BOUND.
    return out;
}

Renderer3D::MotionRetirementStats Renderer3D::motionRetirementStats() const {
    MotionRetirementStats stats;
    stats.liveViews = objectMotionViews_.size();
    stats.fencedTextures = motionRetired_.pendingCount();
    stats.unfencedTextures = motionUnfenced_.size();
    stats.lastGpuCompletedFence = dev_ ? dev_->gpuCompletedFence() : 0;
    auto bytesOf = [this](gfx::TextureHandle handle) -> uint64_t {
        if (!dev_ || !handle.valid()) return 0;
        gfx::TextureInfo t{};
        if (!dev_->textureInfo(handle,t) || t.width <= 0 || t.height <= 0)
            return 0;
        const uint64_t bpp =
            t.format == gfx::PixelFormat::RGBA16F ? 8 :
            t.format == gfx::PixelFormat::RGBA32F ? 16 :
            t.format == gfx::PixelFormat::R8 ? 1 : 4;
        return uint64_t(t.width) * uint64_t(t.height) * bpp;
    };
    for (const auto& p : motionRetired_.pending())
        stats.knownPendingBytes += bytesOf(p.handle);
    for (const auto& h : motionUnfenced_)
        stats.knownPendingBytes += bytesOf(h);
    return stats; // lower bound when RHI cannot describe an allocation
}

void Renderer3D::queueObjectMotionTexture(
    gfx::TextureHandle& texture, uint64_t lastSubmittedFence) {
    if (!texture.valid()) return;
    // Prefer a token from the live backend's own CURRENT GPU submission.
    // This frame's fence covers all previous submissions on its graphics
    // queue, including work referencing the stale texture.
    const uint64_t currentGpuFence = dev_ ? dev_->gpuSubmissionFence() : 0;
    if (currentGpuFence) lastSubmittedFence = currentGpuFence;
    if (lastSubmittedFence)
        motionRetired_.retire(texture,lastSubmittedFence);
    else
        motionUnfenced_.push_back(texture); // not safe to release yet
    texture = {};
}

void Renderer3D::retireObjectMotionView(
    uint64_t viewId, uint64_t lastSubmittedFence) {
    auto it = objectMotionViews_.find(viewId);
    if (it == objectMotionViews_.end()) return;
    // The caller must provide a backend-submitted fence token that covers
    // ALL work referencing this view. A zero token quarantines until GPU idle.
    queueObjectMotionTexture(it->second.target,lastSubmittedFence);
    queueObjectMotionTexture(it->second.depth,lastSubmittedFence);
    queueObjectMotionTexture(it->second.reactive,lastSubmittedFence);
    objectMotionViews_.erase(it);
    if (objectMotionStats_.viewId == viewId) objectMotionStats_ = {};
}

size_t Renderer3D::retireUnregisteredObjectMotionViews(
    const std::vector<uint64_t>& liveViewIds) {
    // Explicit per-host roster; do not infer view liveness from dimensions
    // or a CPU frame timestamp. Copy IDs before erasing map entries.
    const std::set<uint64_t> live(liveViewIds.begin(), liveViewIds.end());
    std::vector<uint64_t> orphanIds;
    orphanIds.reserve(objectMotionViews_.size());
    for (const auto& [id, history] : objectMotionViews_) {
        (void)history;
        if (!live.contains(id)) orphanIds.push_back(id);
    }
    const uint64_t submission = dev_ ? dev_->gpuSubmissionFence() : 0;
    for (const uint64_t id : orphanIds)
        retireObjectMotionView(id, submission);
    return orphanIds.size();
}

size_t Renderer3D::collectCompletedObjectMotion(
    uint64_t completedGpuFence) {
    if (!dev_ || !completedGpuFence) return 0;
    // completedGpuFence MUST come from an actual signaled backend fence.
    return motionRetired_.collect(completedGpuFence,
        [this](gfx::TextureHandle h) { dev_->destroyTexture(h); });
}

size_t Renderer3D::drainObjectMotionAfterGpuIdle() {
    if (!dev_) return 0;
    size_t removed = motionRetired_.drainAfterGpuIdle(
        [this](gfx::TextureHandle h) { dev_->destroyTexture(h); });
    for (auto h : motionUnfenced_)
        if (h.valid()) { dev_->destroyTexture(h); ++removed; }
    motionUnfenced_.clear();
    return removed;
}

void Renderer3D::resetObjectMotionHistory(uint64_t viewId) {
    auto it = objectMotionViews_.find(viewId);
    if (it == objectMotionViews_.end()) return;
    it->second.previous.clear();
    it->second.previousDeformed.clear();
    it->second.valid = false;
}
void Renderer3D::resetAllObjectMotionHistory() {
    for (auto& [id, view] : objectMotionViews_) {
        view.previous.clear();
        view.previousDeformed.clear();
        view.valid = false;
    }
}

void Renderer3D::releaseObjectMotionViewAfterGpuIdle(uint64_t viewId) {
    // The caller must have waited for all submissions referencing the view.
    // We cannot infer this from CPU frameSerial() or viewport close events.
    auto it = objectMotionViews_.find(viewId);
    if (it == objectMotionViews_.end()) return;
    if (dev_) {
        if (it->second.target.valid()) dev_->destroyTexture(it->second.target);
        if (it->second.depth.valid()) dev_->destroyTexture(it->second.depth);
        if (it->second.reactive.valid()) dev_->destroyTexture(it->second.reactive);
    }
    objectMotionViews_.erase(it);
    if (objectMotionStats_.viewId == viewId) objectMotionStats_ = {};
}

// Current-pose coverage is independent of previous transforms and RGBA16F
// velocity support. In particular, it must still run after a camera cut,
// initial frame, or viewport resize, provided the scene depth is readable.
void Renderer3D::renderCurrentFrameReactiveMask(
    PostProcess& post, ObjectMotionHistory& history,
    gfx::TextureHandle sceneDepth, int w, int h) {
    if (!dev_ || !sceneDepth.valid()) return;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    std::uint32_t markupWaterDraws=0;
#endif
    struct MotionU { float current[16], previous[16], params[4]; };
    // Conservative translucent coverage: surfaces whose true motion
    // cannot be reconstructed suppress blur locally via a reactive mask.
    // No previous-pose approximation, no readback, no ECS state changes.
    auto reactiveEligible = [&](const ModelItem& it) {
        if (!it.inView || !it.model || !it.prim || !it.mat ||
            !it.model->vb.valid() || !it.model->ib.valid() ||
            it.indexCount == 0 || !it.rigid || it.joints >= 0 ||
            it.baked || it.morph >= 0 || it.model->geometry ||
            it.mat->shaderGraph || it.materialRole == 1 ||
            it.shadowRole == 2) return false;
        const bool translucent = it.tint.w < 0.99f ||
            it.mat->transparent || alphaBlended(it.mat->alpha) ||
            (it.flags & kDrawTransparent) != 0;
        // Fade parts are skipped by the velocity overlay until their
        // coverage is reproduced. Mark only actual dithered fragments
        // reactive so these LOD boundaries cannot smear the background.
        const bool fade = (it.lodThreshold < 1.0f || it.lodInvert) &&
            it.mat->alpha == AlphaMode::Opaque;
        // Alpha-mask silhouettes (foliage/grilles) require precise material
        // texture cutout; dissolving objects require object-space noise.
        const bool cutout = it.mat->alpha == AlphaMode::Mask;
        const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
            (it.flags & kDrawActorReveal);
        return translucent || fade || cutout || it.dissolve > 0.0f || reveal;
    };
    auto reactiveAnimatedEligible = [&](const ModelItem& it) {
        if (!it.inView || !it.model || !it.prim || !it.mat ||
            !it.model->vb.valid() || !it.model->ib.valid() ||
            !it.indexCount || it.model->geometry ||
            it.materialRole == 1 || it.shadowRole == 2 ||
            it.mat->shaderGraph) return false;
        const bool deform = it.joints >= 0 || it.baked ||
            (it.prim->morphTargets > 0 && it.model->morphTex.valid());
        const bool translucent = it.tint.w < 0.99f ||
            it.mat->transparent || alphaBlended(it.mat->alpha) ||
            (it.flags & kDrawTransparent) != 0;
        // Current-pose reactive silhouettes also protect animated LOD
        // fades and dissolving characters. LOD dither is reproduced in
        // the reactive shader; dissolve is conservative for animated
        // vertex deformation (the exact noise lives in ModelShaders).
        const bool fade = (it.lodThreshold < 1.0f || it.lodInvert) &&
            it.mat->alpha == AlphaMode::Opaque;
        const bool dissolve = it.dissolve > 0.0f && it.dissolve < 1.0f;
        const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
            (it.flags & kDrawActorReveal);
        const bool cutout = it.mat->alpha == AlphaMode::Mask;
        return deform && (translucent || fade || dissolve || reveal || cutout) &&
            (!it.baked || it.model->baked.tex.valid());
    };
    // Water sheets and other immediate MeshVertex draws use DrawItem
    // rather than ModelItem. Their opacity is part of DrawItem::color;
    // the reactive pass reuses those same GPU buffers and transforms.
    const auto meshReactiveEligible = [this](const DrawItem& item) {
        if(!item.mesh || !item.mesh->vb.valid() || !item.mesh->ib.valid() ||
           !item.mesh->indexCount || !(item.color.w>0.001f && item.color.w<0.99f))
            return false;
        if(!(item.flags&kDrawWaterSurface))return true;
        if(!item.waterFlow.validForReplay())return false;
        if(item.waterIndexCount &&
           (item.waterFirstIndex>item.mesh->indexCount ||
            item.waterIndexCount>item.mesh->indexCount-item.waterFirstIndex))return false;
        return !nereidRangeCullingEnabled_ ||
            nereidRangeVisible(item.waterBounds,item.model,viewProj_,clipDepthZeroToOne());
    };
    bool meshReactiveNeeded = false;
    for (const auto& item : items_)
        meshReactiveNeeded |= meshReactiveEligible(item);
    bool rigidReactiveNeeded = false, animatedReactiveNeeded = false;
    bool cutoutReactiveNeeded = false, simpleRigidReactiveNeeded = false;
    bool animatedBakedNeeded = false, animatedSkinNeeded = false;
    for (const auto& it : modelItems_) {
        const bool rigid = reactiveEligible(it);
        rigidReactiveNeeded |= rigid;
        const bool detailed = rigid &&
            (it.mat->alpha == AlphaMode::Mask || it.dissolve > 0.0f ||
             (geometryMainView_ && actorReveal.w > 0.0f &&
              (it.flags & kDrawActorReveal)));
        cutoutReactiveNeeded |= detailed;
        simpleRigidReactiveNeeded |= rigid && !detailed;
        const bool animated = reactiveAnimatedEligible(it);
        animatedReactiveNeeded |= animated;
        if (animated) {
            animatedBakedNeeded |= it.baked;
            animatedSkinNeeded |= !it.baked;
        }
    }
    const bool reactiveNeeded = rigidReactiveNeeded ||
        animatedReactiveNeeded || meshReactiveNeeded ||
        !motionReactiveDraws_.empty();
    // A reactive-only first frame/cut needs its own private scratch
    // depth even when no RGBA16F velocity target can be prepared.
    if (reactiveNeeded && !history.depth.valid()) {
        gfx::TextureDesc scratch{};
        scratch.width = w; scratch.height = h;
        scratch.renderTarget = true;
        scratch.format = gfx::PixelFormat::Depth;
        scratch.filter = gfx::Filter::Nearest;
        scratch.label = "prisma reactive scratch depth";
        history.depth = dev_->createTexture(scratch);
    }
    if (reactiveNeeded && !history.reactive.valid()) {
        gfx::TextureDesc target;
        target.width = w; target.height = h;
        target.renderTarget = true;
        target.format = gfx::PixelFormat::RGBA8;
        target.filter = gfx::Filter::Nearest;
        target.label = "prisma motion reactive mask";
        history.reactive = dev_->createTexture(target);
    }
    if ((rigidReactiveNeeded || meshReactiveNeeded) && !objectMotionReactiveShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = reactive_shaders::kVS;
        shader.glslFragment = reactive_shaders::kFS;
        shader.msl = reactive_shaders::kMSL;
        shader.textureSlots = 1;
        shader.uniformSlots = 1;
        shader.label = "prisma motion reactive coverage";
        objectMotionReactiveShader_ = dev_->createShader(shader);
        if (objectMotionReactiveShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionReactiveShader_;
            pipeline.attrs[0] = {0,gfx::VertexFormat::Float3,0};
            pipeline.attrCount = 1;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA8;
            pipeline.label = "prisma motion reactive coverage";
            objectMotionReactivePipeline_ = dev_->createPipeline(pipeline);
        }
    }
    // Dedicated rigid pass recreates the SAME material alpha cutout and
    // object-space dissolve discard as normal ModelShaders. The simpler
    // untextured shader remains for water and ordinary blended materials.
    if (cutoutReactiveNeeded && !objectMotionReactiveCutoutShader_.valid()) {
        gfx::ShaderDesc shader{};
        shader.glslVertex = reactive_shaders::kCutoutVS;
        shader.glslFragment = reactive_shaders::kCutoutFS;
        shader.msl = reactive_shaders::kCutoutMSL;
        shader.textureSlots = 2; // TEX0 scene depth, TEX1 model base alpha
        shader.uniformSlots = 1;
        shader.label = "prisma rigid alpha/dissolve reactive coverage";
        objectMotionReactiveCutoutShader_ = dev_->createShader(shader);
        if (objectMotionReactiveCutoutShader_.valid()) {
            gfx::PipelineDesc pd{};
            pd.shader = objectMotionReactiveCutoutShader_;
            pd.attrs[0] = {0,gfx::VertexFormat::Float3,0};
            pd.attrs[1] = {2,gfx::VertexFormat::Float2,
                           uint32_t(offsetof(ModelVertex,uv))};
            pd.attrs[2] = {4,gfx::VertexFormat::UByte4N,
                           uint32_t(offsetof(ModelVertex,color))};
            pd.attrCount = 3;
            pd.stride = sizeof(ModelVertex);
            pd.indexType = gfx::IndexType::UInt32;
            pd.cull = gfx::CullMode::None; // alpha-cutout foliage may be two-sided
            pd.depthTest = false; pd.depthWrite = false;
            pd.blend = gfx::BlendMode::Screen;
            pd.colorFormat = gfx::PixelFormat::RGBA8;
            pd.label = shader.label;
            objectMotionReactiveCutoutPipeline_ = dev_->createPipeline(pd);
        }
    }
    if (meshReactiveNeeded && !objectMotionReactiveMeshPipeline_.valid() &&
        objectMotionReactiveShader_.valid()) {
        gfx::PipelineDesc pipeline;
        pipeline.shader = objectMotionReactiveShader_;
        pipeline.attrs[0] = {0,gfx::VertexFormat::Float3,0};
        pipeline.attrCount = 1;
        pipeline.stride = sizeof(MeshVertex);
        pipeline.indexType = gfx::IndexType::UInt32;
        pipeline.cull = gfx::CullMode::None; // water sheets are two-sided
        pipeline.depthTest = false;
        pipeline.depthWrite = false;
        pipeline.blend = gfx::BlendMode::Screen;
        pipeline.colorFormat = gfx::PixelFormat::RGBA8;
        pipeline.label = "prisma mesh water reactive coverage";
        objectMotionReactiveMeshPipeline_ = dev_->createPipeline(pipeline);
    }
    // Deformable translucent models use the same GPU current-pose
    // vertex deformation as their motion shaders, but a coverage-only
    // fragment. The Metal fragment is swapped at shader creation time.
    auto prepareAnimatedReactive = [&](bool baked) {
        auto& shaderHandle = baked ? objectMotionReactiveBakedShader_
                                   : objectMotionReactiveSkinShader_;
        auto& pipelineHandle = baked ? objectMotionReactiveBakedPipeline_
                                     : objectMotionReactiveSkinPipeline_;
        if (shaderHandle.valid()) return;
        const char* vertex = baked ? motion_shaders::kBakedVS :
                                       motion_shaders::kDeformedVS;
        const char* vertexMsl = baked ? motion_shaders::kBakedMSL :
                                          motion_shaders::kDeformedMSL;
        const std::string glsl = reactive_shaders::animatedVertexGlsl(vertex,baked);
        const std::string msl = reactive_shaders::animatedMsl(vertexMsl,baked);
        if (glsl.empty() || (dev_->info().backend==gfx::Backend::Metal && msl.empty())) return; // validate active backend
        gfx::ShaderDesc shader;
        shader.glslVertex = glsl.c_str();
        shader.glslFragment = reactive_shaders::kAnimatedFS;
        shader.msl = msl.c_str();
        shader.textureSlots = 9; // scene depth 0 + morph atlas 8 / baked 7
        shader.uniformSlots = 6;
        shader.label = baked ? "prisma animated baked reactive" :
                               "prisma animated skin reactive";
        shaderHandle = dev_->createShader(shader);
        if (!shaderHandle.valid()) return;
        gfx::PipelineDesc pipeline;
        pipeline.shader = shaderHandle;
        pipeline.attrs[0] = {0,gfx::VertexFormat::Float3,0};
        pipeline.attrs[1] = {2,gfx::VertexFormat::Float2,
                             uint32_t(offsetof(ModelVertex,uv))};
        pipeline.attrs[2] = {4,gfx::VertexFormat::UByte4N,
                             uint32_t(offsetof(ModelVertex,color))};
        pipeline.attrs[3] = {5,gfx::VertexFormat::UByte4,
                             uint32_t(offsetof(ModelVertex,joints))};
        pipeline.attrs[4] = {6,gfx::VertexFormat::UByte4N,
                             uint32_t(offsetof(ModelVertex,weights))};
        pipeline.attrCount = 5;
        pipeline.stride = sizeof(ModelVertex);
        pipeline.indexType = gfx::IndexType::UInt32;
        pipeline.cull = gfx::CullMode::Back;
        pipeline.depthTest = false;
        pipeline.depthWrite = false;
        pipeline.blend = gfx::BlendMode::Screen;
        pipeline.colorFormat = gfx::PixelFormat::RGBA8;
        pipeline.label = shader.label;
        pipelineHandle = dev_->createPipeline(pipeline);
    };
    if (animatedReactiveNeeded) {
        if (animatedBakedNeeded) prepareAnimatedReactive(true);
        if (animatedSkinNeeded) prepareAnimatedReactive(false);
    }
    // Check the pipeline for the ACTUAL provider type. A failed cutout
    // shader must not publish an empty mask merely because the simple
    // water/blend pipeline happened to be prepared.
    const bool anyReactiveProviderReady =
        (simpleRigidReactiveNeeded && objectMotionReactivePipeline_.valid()) ||
        (cutoutReactiveNeeded && objectMotionReactiveCutoutPipeline_.valid()) ||
        (animatedSkinNeeded && objectMotionReactiveSkinPipeline_.valid()) ||
        (animatedBakedNeeded && objectMotionReactiveBakedPipeline_.valid()) ||
        (meshReactiveNeeded && objectMotionReactiveMeshPipeline_.valid()) ||
        !motionReactiveDraws_.empty();
    if (reactiveNeeded && history.reactive.valid() &&
        history.depth.valid() && sceneDepth.valid() && anyReactiveProviderReady) {
        struct ReactiveUniforms {
            float mvp[16], params[4], lod[4];
        };
        static_assert(sizeof(ReactiveUniforms) == 96);
        struct ReactiveCutoutUniforms {
            float mvp[16], params[4], lod[4], uv0[4], uv1[4], maskInfo[4];
            float world[16], reveal[4], revealAxis[4];
        };
        static_assert(sizeof(ReactiveCutoutUniforms) == 240);
        // U1 for the current animated draw; U0 and U3/U4/U5 remain the
        // existing skin/morph/baked deformation ABI. No CPU mesh readback.
        struct ReactiveAnimatedU1 {
            float lod[4], uv0[4], uv1[4], maskInfo[4];
            float world[16], reveal[4], revealAxis[4];
        };
        static_assert(sizeof(ReactiveAnimatedU1) == 160);
        const auto putActorReveal = [&](const ModelItem& it,
                float* world, float* reveal, float* axis) {
            std::memcpy(world,it.world.m,sizeof it.world.m);
            if (!(geometryMainView_ && actorReveal.w > 0.0f &&
                  (it.flags & kDrawActorReveal))) return;
            reveal[0]=actorReveal.x;reveal[1]=actorReveal.y;
            reveal[2]=actorReveal.z;reveal[3]=actorReveal.w;
            const float3 centre{actorReveal.x,actorReveal.y,actorReveal.z};
            const float3 direction=normalize(cam_.ortho ?
                cam_.eye()-cam_.target : cam_.eye()-centre);
            axis[0]=direction.x;axis[1]=direction.y;axis[2]=direction.z;
            axis[3]=cam_.ortho ? 0.0f :
                1.0f/std::max(0.01f,length(cam_.eye()-centre));
        };
        struct ReactiveMorphU {
            float currentW[8] = {}, previousW[8] = {};
            float info[4] = {}, info2[4] = {};
        };
        gfx::PassDesc maskPass;
        maskPass.colorTarget = history.reactive;
        maskPass.depthTarget = history.depth;
        maskPass.clearColor[0] = maskPass.clearColor[1] =
            maskPass.clearColor[2] = maskPass.clearColor[3] = 0.0f;
        maskPass.clearColorEnabled = true;
        maskPass.clearDepthEnabled = true;
        dev_->beginPass(maskPass);
        dev_->setViewport({0,0,w,h});
        dev_->setTexture(0,sceneDepth);
        for (const auto& it : modelItems_) {
            if (!reactiveEligible(it)) continue;
            const bool cutout = it.mat->alpha == AlphaMode::Mask;
            const bool dissolve = it.dissolve > 0.0f;
            const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
                (it.flags & kDrawActorReveal);
            const bool detailed = cutout || dissolve || reveal;
            const auto pipeline = detailed ? objectMotionReactiveCutoutPipeline_ :
                                             objectMotionReactivePipeline_;
            if (!pipeline.valid()) { ++objectMotionStats_.rejected; continue; }
            dev_->setPipeline(pipeline);
            const mat4 mvp = viewProj_ * it.world;
            const bool fade = it.lodThreshold < 1.0f || it.lodInvert;
            if (fade) ++objectMotionStats_.lodReactiveDraws;
            if (detailed) {
                ReactiveCutoutUniforms u{};
                std::memcpy(u.mvp,mvp.m,sizeof u.mvp);
                u.params[0] = float(w); u.params[1] = float(h);
                u.params[2] = 1.0f;
                u.lod[0] = it.lodThreshold;
                u.lod[1] = it.lodInvert ? 1.0f : 0.0f;
                u.lod[2] = fade ? 1.0f : 0.0f;
                u.uv0[0] = it.mat->uvOffset.x;
                u.uv0[1] = it.mat->uvOffset.y;
                u.uv0[2] = it.mat->uvScale.x;
                u.uv0[3] = it.mat->uvScale.y;
                u.uv1[0] = it.mat->uvRotation;
                u.maskInfo[0] = it.mat->baseColor.w;
                // TeamMode::BaseAlpha / VertexAlpha override base.a in
                // ModelShaders; a vertex color alpha must NOT be multiplied
                // a second time for their ALPHAMASK discard decision.
                const bool overrideAlpha = it.mat->team == TeamMode::BaseAlpha ||
                                           it.mat->team == TeamMode::VertexAlpha;
                u.maskInfo[1] = it.mat->vertexColors &&
                    !it.mat->vertexOcclusion && !overrideAlpha ? 1.0f : 0.0f;
                u.maskInfo[2] = cutout ? it.mat->alphaCutoff : -1.0f;
                u.maskInfo[3] = dissolve ? std::clamp(it.dissolve,0.0f,1.0f) : 0.0f;
                putActorReveal(it,u.world,u.reveal,u.revealAxis);
                if (reveal) ++objectMotionStats_.actorRevealReactiveDraws;
                gfx::TextureHandle base = white_;
                // BaseAlpha explicitly ignores the source texture's alpha
                // in the normal material shader (only its team tint uses it).
                if (it.mat->team != TeamMode::BaseAlpha &&
                    it.mat->baseTex >= 0 &&
                    size_t(it.mat->baseTex) < it.model->images.size()) {
                    const auto t=resolvedMaterialTexture(*it.model,*it.mat,&Material::baseTex);
                    if (t.valid()) base=t;
                }
                dev_->setUniforms(0,&u,sizeof u);
                dev_->setTexture(1,base);
                ++objectMotionStats_.cutoutReactiveDraws;
                if (dissolve) ++objectMotionStats_.dissolveReactiveDraws;
            } else {
                ReactiveUniforms u{};
                std::memcpy(u.mvp,mvp.m,sizeof u.mvp);
                u.params[0] = float(w); u.params[1] = float(h);
                u.params[2] = 1.0f; // conservative coverage, not alpha parity
                u.lod[0] = it.lodThreshold;
                u.lod[1] = it.lodInvert ? 1.0f : 0.0f;
                u.lod[2] = fade ? 1.0f : 0.0f;
                dev_->setUniforms(0,&u,sizeof u);
            }
            dev_->setVertexBuffer(it.model->vb);
            dev_->setIndexBuffer(it.model->ib);
            dev_->drawIndexed(it.indexCount,
                it.firstIndex + it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex));
            ++objectMotionStats_.reactiveDraws;
        }

        // Actual water/transparent immediate mesh submissions. This
        // includes unit TerrainRenderer water surfaces, which queue
        // Renderer3D::drawMesh(water_, ..., waterColor) before render.
        // We reuse exactly the submitted mesh GPU geometry and matrix.
        if (objectMotionReactiveMeshPipeline_.valid()) {
            dev_->setPipeline(objectMotionReactiveMeshPipeline_);
            dev_->setTexture(0,sceneDepth);
            for (const DrawItem& item : items_) {
                if (!meshReactiveEligible(item)) continue;
                ReactiveUniforms uniforms{};
                const mat4 mvp = viewProj_ * item.model;
                std::memcpy(uniforms.mvp,mvp.m,sizeof uniforms.mvp);
                uniforms.params[0] = float(w);
                uniforms.params[1] = float(h);
                uniforms.params[2] = std::clamp(item.color.w,0.0f,1.0f);
                dev_->setUniforms(0,&uniforms,sizeof uniforms);
                dev_->setVertexBuffer(item.mesh->vb);
                dev_->setIndexBuffer(item.mesh->ib);
                // A tiled NEREID mesh shares its VB/IB. Replaying the full
                // mesh for every range would multiply coverage and work.
                const bool ranged=(item.flags&kDrawWaterSurface)&&item.waterIndexCount;
                dev_->drawIndexed(ranged?item.waterIndexCount:item.mesh->indexCount,
                                  ranged?item.waterFirstIndex:0);
                ++objectMotionStats_.reactiveMeshDraws;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
                if(markupReactiveRequest_.valid()&&(item.flags&kDrawWaterSurface))++markupWaterDraws;
#endif
            }
        }
        // Animated translucent current-pose silhouettes. We intentionally
        // use the current pose for both vertex parameters: the fragment
        // writes coverage, NOT velocity. Thus this works without an ID.
        for (const auto& it : modelItems_) {
            if (!reactiveAnimatedEligible(it)) continue;
            const bool baked = it.baked;
            const auto pipeline = baked ? objectMotionReactiveBakedPipeline_
                                         : objectMotionReactiveSkinPipeline_;
            if (!pipeline.valid()) continue;
            const bool morph = it.prim->morphTargets > 0 &&
                               it.model->morphTex.valid();
            const bool skin = it.joints >= 0;
            if (skin &&
                (it.joints < 0 ||
                 size_t(it.joints) + size_t(kMaxPaletteJoints) * 12 >
                     jointData_.size())) {
                ++objectMotionStats_.rejected;
                continue;
            }
            if (morph && it.morph >= 0 &&
                size_t(it.morph) + size_t(kMaxMorphTargets) >
                    morphData_.size()) {
                ++objectMotionStats_.rejected;
                continue;
            }
            MotionU position{};
            const mat4 mvp = viewProj_ * it.world;
            std::memcpy(position.current,mvp.m,sizeof position.current);
            std::memcpy(position.previous,mvp.m,sizeof position.previous);
            position.params[0] = float(w);
            position.params[1] = float(h);
            position.params[2] = baked ? (morph ? 1.0f : 0.0f) :
                                         (skin ? 1.0f : 0.0f);
            position.params[3] = !baked && morph ? 1.0f : 0.0f;

            ReactiveMorphU mo{};
            if (morph) {
                if (it.morph >= 0) {
                    std::memcpy(mo.currentW,morphData_.data()+it.morph,
                                sizeof mo.currentW);
                    std::memcpy(mo.previousW,mo.currentW,sizeof mo.previousW);
                }
                mo.info[0] = float(it.prim->morphTexel);
                mo.info[1] = float(it.prim->firstVertex);
                mo.info[2] = float(it.prim->vertexCount);
                mo.info[3] = float(it.prim->morphTargets);
                mo.info2[0] = float(it.model->morphTexWidth);
            }

            dev_->setPipeline(pipeline);
            dev_->setUniforms(0,&position,sizeof position);
            const bool fade = it.lodThreshold < 1.0f || it.lodInvert;
            const bool cutout = it.mat->alpha == AlphaMode::Mask;
            const bool dissolve = it.dissolve > 0.0f;
            const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
                (it.flags & kDrawActorReveal);
            ReactiveAnimatedU1 coverage{};
            coverage.lod[0] = it.lodThreshold;
            coverage.lod[1] = it.lodInvert ? 1.0f : 0.0f;
            coverage.lod[2] = fade ? 1.0f : 0.0f;
            coverage.uv0[0] = it.mat->uvOffset.x;
            coverage.uv0[1] = it.mat->uvOffset.y;
            coverage.uv0[2] = it.mat->uvScale.x;
            coverage.uv0[3] = it.mat->uvScale.y;
            coverage.uv1[0] = it.mat->uvRotation;
            coverage.maskInfo[0] = it.mat->baseColor.w;
            const bool overrideAlpha = it.mat->team == TeamMode::BaseAlpha ||
                                       it.mat->team == TeamMode::VertexAlpha;
            coverage.maskInfo[1] = it.mat->vertexColors &&
                !it.mat->vertexOcclusion && !overrideAlpha ? 1.0f : 0.0f;
            coverage.maskInfo[2] = cutout ? it.mat->alphaCutoff : -1.0f;
            coverage.maskInfo[3] = dissolve ?
                std::clamp(it.dissolve,0.0f,1.0f) : 0.0f;
            putActorReveal(it,coverage.world,coverage.reveal,coverage.revealAxis);
            dev_->setUniforms(1,&coverage,sizeof coverage);
            if (fade) ++objectMotionStats_.lodReactiveDraws;
            if (dissolve) ++objectMotionStats_.dissolveReactiveDraws;
            if (cutout) ++objectMotionStats_.cutoutReactiveDraws;
            if (reveal) ++objectMotionStats_.actorRevealReactiveDraws;
            dev_->setTexture(0,sceneDepth);
            gfx::TextureHandle base=white_;
            if (it.mat->team != TeamMode::BaseAlpha &&
                it.mat->baseTex >= 0 &&
                size_t(it.mat->baseTex) < it.model->images.size()) {
                const auto t=resolvedMaterialTexture(*it.model,*it.mat,&Material::baseTex);
                if (t.valid()) base=t;
            }
            dev_->setTexture(1,base);
            if (baked) {
                float palette[80] = {};
                for (size_t j=0;j<it.prim->jointPalette.size() && j<80;++j)
                    palette[j] = float(it.prim->jointPalette[j]);
                float animation[8] = {
                    it.anim.x,it.anim.y,it.anim.z,it.anim.w,
                    it.anim.x,it.anim.y,it.anim.z,it.anim.w
                };
                dev_->setUniforms(3,palette,sizeof palette);
                dev_->setUniforms(4,animation,sizeof animation);
                dev_->setUniforms(5,&mo,sizeof mo);
                dev_->setTexture(7,it.model->baked.tex);
            } else {
                float joints[size_t(kMaxPaletteJoints)*12] = {};
                if (skin)
                    std::memcpy(joints,jointData_.data()+it.joints,
                                sizeof joints);
                dev_->setUniforms(3,joints,sizeof joints);
                dev_->setUniforms(4,joints,sizeof joints);
                dev_->setUniforms(5,&mo,sizeof mo);
            }
            dev_->setTexture(8,morph ? it.model->morphTex : white_);
            dev_->setVertexBuffer(it.model->vb);
            dev_->setIndexBuffer(it.model->ib);
            dev_->drawIndexed(it.indexCount,
                it.firstIndex + it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex));
            ++objectMotionStats_.reactiveAnimatedDraws;
        }

        // Optional water/particles/custom extensions. The GPU pass and
        // viewport are already active. Clients must blend coverage over
        // previous layers (Screen union) and must not end the pass.
        for (auto& renderReactive : motionReactiveDraws_) {
            renderReactive(*dev_,sceneDepth,w,h);
            ++objectMotionStats_.reactiveCallbacks;
        }
        dev_->endPass();
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        if(markupReactiveRequest_.valid()&&w>0&&h>0&&
           markupReactiveRequest_.width==std::uint32_t(w)&&markupReactiveRequest_.height==std::uint32_t(h)) {
            const markup::ReactiveDrawCounts counts{
                objectMotionStats_.reactiveDraws,objectMotionStats_.reactiveAnimatedDraws,
                objectMotionStats_.reactiveMeshDraws,markupWaterDraws,objectMotionStats_.reactiveCallbacks};
            markupReactiveResult_=markup::scheduleReactiveReadback(*dev_,markupReactiveRequest_,history.reactive,counts);
        }
#endif
        post.acceptMotionReactiveMask(MotionTextureInput::declared(
            history.reactive,w,h,gfx::PixelFormat::RGBA8));
        objectMotionStats_.reactiveSubmitted = true;
    } else {
        // Callbacks are frame-scoped and discarded at resolvePrisma().
        // Expose why an authored callback could not be invoked rather
        // than reusing it in another camera's subsequent scene.
        objectMotionStats_.reactiveCallbacksDropped +=
            static_cast<uint32_t>(motionReactiveDraws_.size());
    }

}

void Renderer3D::renderObjectMotionVectors(PostProcess& post) {
    objectMotionStats_ = {};
    if (!post.wantsObjectMotionVectors() || !dev_) {
        objectMotionStats_.reactiveCallbacksDropped =
            static_cast<uint32_t>(motionReactiveDraws_.size());
        return;
    }
    uint64_t viewId = 0;
    mat4 previousCamera;
    const bool previousCameraValid =
        post.objectMotionContext(viewId, previousCamera);
    auto& history = objectMotionViews_[viewId];
    objectMotionStats_.viewId = viewId;
    const uint64_t epoch = post.objectMotionEpoch(viewId);
    if (history.epoch != epoch) {
        history.previous.clear();
        history.previousDeformed.clear();
        history.valid = false;
        history.epoch = epoch;
    }

    // Collect current rigid-node transforms once, before any optional GPU pass.
    // Stable (entity,node) pairs are the identity: repeated primitives and
    // instancing batches cannot accidentally advance history multiple times.
    using Key = std::pair<uint64_t, int>;
    std::map<Key, MotionRigidPose> current;
    auto eligible = [](const ModelItem& it) {
        return it.motionPersistentId != 0 && it.motionNodeIndex >= 0 &&
            it.rigid && it.inView && it.tint.w >= 0.99f &&
            it.dissolve <= 0.0f && it.joints < 0 && !it.baked &&
            it.morph < 0 && (!it.prim || it.prim->morphTargets == 0 ||
            !it.model || !it.model->morphTex.valid()) &&
            it.materialRole != 1 && it.shadowRole != 2 &&
            it.lodThreshold >= 1.0f && !it.lodInvert &&
            it.mat && (it.mat->alpha == AlphaMode::Opaque ||
             it.mat->alpha == AlphaMode::Mask) && !it.mat->shaderGraph &&
            it.mat->team == TeamMode::None && !it.mat->transparent && !(it.flags & kDrawTransparent) &&
            it.model && !it.model->geometry && it.model->vb.valid() &&
            it.model->ib.valid() && it.indexCount > 0;
    };
    for (const auto& it : modelItems_)
        if (eligible(it))
            current.try_emplace(Key{it.motionPersistentId,it.motionNodeIndex},
                                MotionRigidPose{it.model,it.world});

    using DeformKey = std::tuple<uint64_t,int,size_t>;
    std::map<DeformKey, MotionDeformPose> currentDeformed;
    auto deformEligible = [&](const ModelItem& it) {
        if (!it.motionPersistentId || it.motionNodeIndex < 0 ||
            !it.inView || !it.model || !it.prim || !it.mat ||
            !it.model->vb.valid() || !it.model->ib.valid() ||
            it.model->geometry || it.indexCount == 0 ||
            it.mat->shaderGraph)
            return false;
        const bool hasMorph = it.prim->morphTargets > 0 &&
                              it.model->morphTex.valid();
        const bool hasSkin = it.joints >= 0;
        // Mixed baked-clip + morph uses the dedicated Stage 29 shader:
        // morph deltas are applied before texture-atlas skinning.
        const bool bakedEligible = it.baked && it.model->baked.tex.valid() &&
            it.prim->jointPalette.size() <= 80 &&
            (!hasMorph || it.prim->morphTargets <= kMaxMorphTargets);
        return (hasSkin || hasMorph || bakedEligible) &&
            !(it.baked && !bakedEligible) && it.tint.w >= 0.99f &&
            it.dissolve <= 0.0f && it.materialRole != 1 &&
            it.shadowRole != 2 && it.lodThreshold >= 1.0f &&
            !it.lodInvert && it.mat->alpha == AlphaMode::Opaque &&
            !it.mat->transparent && !(it.flags & kDrawTransparent);
    };
    for (const auto& it : modelItems_) {
        if (!deformEligible(it)) continue;
        MotionDeformPose pose;
        pose.world = it.world;
        pose.sourceModel = it.model;
        pose.hasSkin = it.joints >= 0;
        pose.baked = it.baked;
        pose.animation = it.anim;
        if (pose.hasSkin &&
            size_t(it.joints) + pose.joints.size() <= jointData_.size())
            std::memcpy(pose.joints.data(), jointData_.data() + it.joints,
                        pose.joints.size()*sizeof(float));
        else if (pose.hasSkin) continue;
        if (it.morph >= 0 &&
            size_t(it.morph) + pose.weights.size() <= morphData_.size())
            std::memcpy(pose.weights.data(),morphData_.data()+it.morph,
                        pose.weights.size()*sizeof(float));
        currentDeformed[{it.motionPersistentId,it.motionNodeIndex,
                         it.geometryPrimitive}] = std::move(pose);
    }

    // Velocity requires a previously admitted camera and transform epoch;
    // current-frame reactive coverage does not. Never submit a fake zero
    // velocity buffer on an initial frame/cut/resize.
    const int w = std::max(sceneW_,1), h = std::max(sceneH_,1);
    const bool resize = (history.width != 0 && history.height != 0) &&
                        (history.width != w || history.height != h);
    const bool velocityHistoryReady =
        previousCameraValid && history.valid && !resize;
    objectMotionStats_.velocitySeedOnly = !velocityHistoryReady;
    if (resize) {
        queueObjectMotionTexture(history.target,motionLastSubmittedFence_);
        queueObjectMotionTexture(history.depth,motionLastSubmittedFence_);
        queueObjectMotionTexture(history.reactive,motionLastSubmittedFence_);
    }
    history.width = w; history.height = h;
    history.valid = true;
    const auto sceneDepth = post.objectMotionSceneDepth();
    if (!sceneDepth.valid()) {
        objectMotionStats_.reactiveCallbacksDropped =
            static_cast<uint32_t>(motionReactiveDraws_.size());
        history.previous = std::move(current);
        history.previousDeformed = std::move(currentDeformed);
        return; // neither velocity nor the reactive mask can sample depth
    }

    // Only the velocity producer needs signed RGBA16F and previous poses.
    // The RGBA8 reactive producer below remains available without either.
    if (velocityHistoryReady && dev_->supports(gfx::PixelFormat::RGBA16F)) {
    if (!history.target.valid()) {
        gfx::TextureDesc desc;
        desc.width = w; desc.height = h;
        desc.renderTarget = true;
        desc.format = gfx::PixelFormat::RGBA16F;
        desc.filter = gfx::Filter::Nearest;
        desc.label = "prisma rigid motion velocity";
        history.target = dev_->createTexture(desc);
    }
    if (!history.depth.valid()) {
        gfx::TextureDesc desc;
        desc.width = w; desc.height = h;
        desc.renderTarget = true;
        desc.format = gfx::PixelFormat::Depth;
        desc.filter = gfx::Filter::Nearest;
        desc.label = "prisma rigid motion scratch depth";
        history.depth = dev_->createTexture(desc);
    }
    if (!objectMotionPipeline_.valid() && !objectMotionShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kVS;
        shader.glslFragment = motion_shaders::kFS;
        shader.msl = motion_shaders::kMSL;
        shader.textureSlots = 1; shader.uniformSlots = 1;
        shader.label = "prisma rigid motion overlay";
        objectMotionShader_ = dev_->createShader(shader);
        if (objectMotionShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrCount = 1;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma rigid motion overlay";
            objectMotionPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionInstancedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kInstancedVS;
        shader.glslFragment = motion_shaders::kInstancedFS;
        shader.msl = motion_shaders::kInstancedMSL;
        shader.textureSlots = 1;
        shader.uniformSlots = 1;
        shader.label = "prisma batched rigid velocity";
        objectMotionInstancedShader_ = dev_->createShader(shader);
        if (objectMotionInstancedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionInstancedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrCount = 1;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma batched rigid velocity";
            objectMotionInstancedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionDeformedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kDeformedVS;
        shader.glslFragment = motion_shaders::kFS;
        shader.msl = motion_shaders::kDeformedMSL;
        shader.textureSlots = 9; // original morph delta texture at slot 8
        shader.uniformSlots = 6; // U0 plus current/previous palette U3/U4 and morph U5
        shader.label = "prisma skinned morph velocity";
        objectMotionDeformedShader_ = dev_->createShader(shader);
        if (objectMotionDeformedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionDeformedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrs[1] = {5, gfx::VertexFormat::UByte4,
                                 uint32_t(offsetof(ModelVertex,joints))};
            pipeline.attrs[2] = {6, gfx::VertexFormat::UByte4N,
                                 uint32_t(offsetof(ModelVertex,weights))};
            pipeline.attrCount = 3;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma skinned morph velocity";
            objectMotionDeformedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionBakedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kBakedVS;
        shader.glslFragment = motion_shaders::kFS;
        shader.msl = motion_shaders::kBakedMSL;
        shader.textureSlots = 9; // texture 0 scene depth, 7 baked atlas, 8 morph deltas
        shader.uniformSlots = 6; // U0, U3 palette, U4 animation, U5 prior/current morph
        shader.label = "prisma baked animation velocity";
        objectMotionBakedShader_ = dev_->createShader(shader);
        if (objectMotionBakedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionBakedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrs[1] = {5, gfx::VertexFormat::UByte4,
                                 uint32_t(offsetof(ModelVertex,joints))};
            pipeline.attrs[2] = {6, gfx::VertexFormat::UByte4N,
                                 uint32_t(offsetof(ModelVertex,weights))};
            pipeline.attrCount = 3;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma baked animation velocity";
            objectMotionBakedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionMaskedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kMaskedVS;
        shader.glslFragment = motion_shaders::kMaskedFS;
        shader.msl = motion_shaders::kMaskedMSL;
        shader.textureSlots = 2; // sampled scene depth + alpha base texture
        shader.uniformSlots = 1;
        shader.label = "prisma alpha-cutout velocity";
        objectMotionMaskedShader_ = dev_->createShader(shader);
        if (objectMotionMaskedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionMaskedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrs[1] = {2, gfx::VertexFormat::Float2,
                                 uint32_t(offsetof(ModelVertex,uv))};
            pipeline.attrs[2] = {4, gfx::VertexFormat::UByte4N,
                                 uint32_t(offsetof(ModelVertex,color))};
            pipeline.attrCount = 3;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma alpha-cutout velocity";
            objectMotionMaskedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (history.target.valid() && history.depth.valid()) {
        struct MotionU {
            float current[16], previous[16], params[4];
        };
        // The reactive pass is independent from object-velocity shaders:
        // transparent water/particles providers must still run if a rigid
        // motion pipeline is unavailable on a particular backend.
        if (objectMotionPipeline_.valid()) {
        gfx::PassDesc pass;
        pass.colorTarget = history.target;
        pass.depthTarget = history.depth; // NEVER sample and attach scene depth
        pass.clearColor[0] = pass.clearColor[1] = 0.0f;
        pass.clearColor[2] = pass.clearColor[3] = 0.0f; // B=0: no object
        pass.clearColorEnabled = true;
        pass.clearDepthEnabled = true;
        dev_->beginPass(pass);
        dev_->setViewport({0,0,w,h});
        dev_->setPipeline(objectMotionPipeline_);
        dev_->setTexture(0, sceneDepth);
        // Geometry-equivalent rigid draws can share one instanced velocity
        // submission even when their ordinary material states differ.
        // The source Model pointer is part of the key: model buffer IDs,
        // index offsets and base vertex must be identical in one batch.
        using BatchKey = std::tuple<const Model*, uint32_t, uint32_t>;
        std::map<BatchKey, std::vector<const ModelItem*>> batches;
        for (const auto& it : modelItems_) {
            if (!eligible(it) || it.mat->alpha == AlphaMode::Mask ||
                it.macroTemporalDepthEncoded) continue;
            batches[{it.model,it.firstIndex,it.indexCount}].push_back(&it);
        }
        struct BatchU {
            float current[16][16];
            float previous[16][16];
            float params[4];
        };
        static_assert(sizeof(BatchU) <= 4096);
        const auto lastModel = [&](const ModelItem& it) {
            const Key key{it.motionPersistentId,it.motionNodeIndex};
            const auto previous = history.previous.find(key);
            return previous == history.previous.end() ||
                   previous->second.sourceModel != it.model
                ? it.world : previous->second.world;
        };
        for (const auto& [key, items] : batches) {
            for (size_t first = 0; first < items.size();) {
                const size_t n = objectMotionInstancedPipeline_.valid()
                    ? std::min<size_t>(16,items.size()-first) : 1;
                const ModelItem& sample = *items[first];
                if (n > 1) {
                    BatchU uniforms{};
                    uniforms.params[0] = float(w);
                    uniforms.params[1] = float(h);
                    uniforms.params[2] = dev_->info().renderTargetFlipY ? 1.0f : 0.0f;
                    for (size_t i=0; i<n; ++i) {
                        const ModelItem& it = *items[first+i];
                        const mat4 currentMvp = viewProj_ * it.world;
                        const mat4 previousMvp = previousCamera * lastModel(it);
                        std::memcpy(uniforms.current[i], currentMvp.m, sizeof currentMvp.m);
                        std::memcpy(uniforms.previous[i], previousMvp.m, sizeof previousMvp.m);
                    }
                    dev_->setPipeline(objectMotionInstancedPipeline_);
                    dev_->setUniforms(0,&uniforms,sizeof uniforms);
                } else {
                    const mat4 currentMvp = viewProj_ * sample.world;
                    const mat4 previousMvp = previousCamera * lastModel(sample);
                    MotionU uniforms{};
                    std::memcpy(uniforms.current,currentMvp.m,sizeof uniforms.current);
                    std::memcpy(uniforms.previous,previousMvp.m,sizeof uniforms.previous);
                    uniforms.params[0] = float(w);
                    uniforms.params[1] = float(h);
                    uniforms.params[2] = dev_->info().renderTargetFlipY ? 1.0f : 0.0f;
                    dev_->setPipeline(objectMotionPipeline_);
                    dev_->setUniforms(0,&uniforms,sizeof uniforms);
                }
                dev_->setVertexBuffer(sample.model->vb);
                dev_->setIndexBuffer(sample.model->ib);
                dev_->drawIndexed(sample.indexCount,
                    sample.firstIndex + sample.model->gpuFirstIndex,
                    int32_t(sample.model->gpuBaseVertex),
                    static_cast<uint32_t>(n));
                objectMotionStats_.rigidDraws++;
                objectMotionStats_.rigidInstances += static_cast<uint32_t>(n);
                first += n;
            }
        }
        // Alpha-mask replay must happen after rigid batches, before the
        // deformable pass, so cut-out fragments never mark empty pixels
        // with a bogus object velocity.
        if (objectMotionMaskedPipeline_.valid()) {
            struct MaskU {
                float current[16], previous[16], params[4];
                float uvTransform0[4], uvTransform1[4];
            };
            dev_->setPipeline(objectMotionMaskedPipeline_);
            for (const auto& it : modelItems_) {
                if (!eligible(it) || it.mat->alpha != AlphaMode::Mask ||
                    it.macroTemporalDepthEncoded)
                    continue;
                const Key key{it.motionPersistentId,it.motionNodeIndex};
                const auto previous = history.previous.find(key);
                if (previous == history.previous.end() ||
                    previous->second.sourceModel != it.model) continue;
                const mat4 currentMvp = viewProj_ * it.world;
                const mat4 previousMvp = previousCamera * previous->second.world;
                MaskU u{};
                std::memcpy(u.current,currentMvp.m,sizeof u.current);
                std::memcpy(u.previous,previousMvp.m,sizeof u.previous);
                u.params[0]=float(w); u.params[1]=float(h);
                u.uvTransform0[0]=it.mat->uvOffset.x;
                u.uvTransform0[1]=it.mat->uvOffset.y;
                u.uvTransform0[2]=it.mat->uvScale.x;
                u.uvTransform0[3]=it.mat->uvScale.y;
                u.uvTransform1[0]=it.mat->uvRotation;
                u.uvTransform1[1]=it.mat->alphaCutoff;
                u.uvTransform1[2]=it.mat->baseColor.w;
                u.uvTransform1[3]=it.mat->vertexColors ? 1.0f : 0.0f;
                dev_->setUniforms(0,&u,sizeof u);
                gfx::TextureHandle base=white_;
                if (it.mat->baseTex >= 0 &&
                    size_t(it.mat->baseTex) < it.model->images.size()) {
                    auto tex=resolvedMaterialTexture(*it.model,*it.mat,&Material::baseTex);
                    if (tex.valid()) base=tex;
                }
                dev_->setTexture(1,base);
                dev_->setVertexBuffer(it.model->vb);
                dev_->setIndexBuffer(it.model->ib);
                dev_->drawIndexed(it.indexCount,
                    it.firstIndex + it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex));
                objectMotionStats_.cutoutDraws++;
            }
        }
        // Re-evaluate vertex deformation for BOTH poses. Current and prior
        // palette buffers are independent U3/U4 blocks (each <= 4KB).
        // Morph deltas are read from the same immutable model texture, with
        // current and previous weights in U5. No CPU mesh readback.
        if (objectMotionDeformedPipeline_.valid()) {
            struct MorphU {
                float currentW[8] = {};
                float previousW[8] = {};
                float info[4] = {};
                float info2[4] = {};
            };
            static_assert(sizeof(MorphU) <= 4096);
            dev_->setPipeline(objectMotionDeformedPipeline_);
            for (const auto& it : modelItems_) {
                if (!deformEligible(it)) continue;
                const DeformKey key{it.motionPersistentId,it.motionNodeIndex,
                                    it.geometryPrimitive};
                const auto prior = history.previousDeformed.find(key);
                const auto now = currentDeformed.find(key);
                if (prior == history.previousDeformed.end() ||
                    now == currentDeformed.end() ||
                    prior->second.hasSkin != now->second.hasSkin ||
                    prior->second.baked != now->second.baked ||
                    prior->second.sourceModel != now->second.sourceModel ||
                    it.baked) { ++objectMotionStats_.rejected; continue; }
                const auto& cur = now->second;
                const auto& prev = prior->second;
                const mat4 currentMvp = viewProj_ * cur.world;
                const mat4 previousMvp = previousCamera * prev.world;
                MotionU u{};
                std::memcpy(u.current,currentMvp.m,sizeof u.current);
                std::memcpy(u.previous,previousMvp.m,sizeof u.previous);
                u.params[0] = float(w);
                u.params[1] = float(h);
                u.params[2] = cur.hasSkin ? 1.0f : 0.0f;
                const bool morph = it.prim->morphTargets > 0 &&
                                   it.model->morphTex.valid();
                u.params[3] = morph ? 1.0f : 0.0f;
                MorphU mo{};
                std::memcpy(mo.currentW,cur.weights.data(),sizeof mo.currentW);
                std::memcpy(mo.previousW,prev.weights.data(),sizeof mo.previousW);
                if (morph) {
                    mo.info[0] = float(it.prim->morphTexel);
                    mo.info[1] = float(it.prim->firstVertex);
                    mo.info[2] = float(it.prim->vertexCount);
                    mo.info[3] = float(it.prim->morphTargets);
                    mo.info2[0] = float(it.model->morphTexWidth);
                }
                dev_->setUniforms(0,&u,sizeof u);
                dev_->setUniforms(3,cur.joints.data(),
                                  cur.joints.size()*sizeof(float));
                dev_->setUniforms(4,prev.joints.data(),
                                  prev.joints.size()*sizeof(float));
                dev_->setUniforms(5,&mo,sizeof mo);
                if (morph) dev_->setTexture(8,it.model->morphTex);
                dev_->setVertexBuffer(it.model->vb);
                dev_->setIndexBuffer(it.model->ib);
                dev_->drawIndexed(it.indexCount,
                    it.firstIndex + it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex));
                objectMotionStats_.skinnedDraws++;
            }
        }
        // Texture-baked animation: rows A/B and blend are independently
        // sampled for current and previous pose. Keep this separate from
        // CPU-palette skinning; no animation state is written back to ECS.
        if (objectMotionBakedPipeline_.valid()) {
            struct BakedMotionU {
                float current[16], previous[16], params[4];
            };
            struct BakedAnimU {
                float current[4], previous[4];
            };
            struct BakedMorphU {
                float current[8] = {};
                float previous[8] = {};
                float info[4] = {};
                float info2[4] = {};
            };
            static_assert(sizeof(BakedMorphU) <= 4096);
            dev_->setPipeline(objectMotionBakedPipeline_);
            for (const auto& it : modelItems_) {
                if (!it.baked || !deformEligible(it)) continue;
                const DeformKey key{it.motionPersistentId,it.motionNodeIndex,
                                     it.geometryPrimitive};
                const auto before = history.previousDeformed.find(key);
                const auto now = currentDeformed.find(key);
                if (before == history.previousDeformed.end() ||
                    now == currentDeformed.end() ||
                    before->second.sourceModel != now->second.sourceModel ||
                    !before->second.baked) continue;
                const mat4 currentMvp = viewProj_ * now->second.world;
                const mat4 previousMvp = previousCamera * before->second.world;
                BakedMotionU u{};
                std::memcpy(u.current,currentMvp.m,sizeof u.current);
                std::memcpy(u.previous,previousMvp.m,sizeof u.previous);
                u.params[0] = float(w); u.params[1] = float(h);
                const bool hasMorph = it.prim->morphTargets > 0 &&
                                      it.model->morphTex.valid();
                u.params[2] = hasMorph ? 1.0f : 0.0f;
                float palette[80] = {};
                for (size_t i=0;i<it.prim->jointPalette.size() && i<80;++i)
                    palette[i] = float(it.prim->jointPalette[i]);
                BakedAnimU anim{};
                const auto& a = now->second.animation, b = before->second.animation;
                anim.current[0]=a.x; anim.current[1]=a.y;
                anim.current[2]=a.z; anim.current[3]=a.w;
                anim.previous[0]=b.x; anim.previous[1]=b.y;
                anim.previous[2]=b.z; anim.previous[3]=b.w;
                BakedMorphU morph{};
                if (hasMorph) {
                    std::memcpy(morph.current,now->second.weights.data(),
                                sizeof morph.current);
                    std::memcpy(morph.previous,before->second.weights.data(),
                                sizeof morph.previous);
                    morph.info[0] = float(it.prim->morphTexel);
                    morph.info[1] = float(it.prim->firstVertex);
                    morph.info[2] = float(it.prim->vertexCount);
                    morph.info[3] = float(it.prim->morphTargets);
                    morph.info2[0] = float(it.model->morphTexWidth);
                }
                dev_->setUniforms(0,&u,sizeof u);
                dev_->setUniforms(3,palette,sizeof palette);
                dev_->setUniforms(4,&anim,sizeof anim);
                dev_->setUniforms(5,&morph,sizeof morph);
                dev_->setTexture(7,it.model->baked.tex);
                dev_->setTexture(8,hasMorph ? it.model->morphTex : white_);
                dev_->setVertexBuffer(it.model->vb);
                dev_->setIndexBuffer(it.model->ib);
                dev_->drawIndexed(it.indexCount,
                    it.firstIndex + it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex));
                objectMotionStats_.bakedDraws++;
            }
        }
        dev_->endPass();
        objectMotionStats_.submitted = true;
        post.acceptObjectMotionVectors(MotionTextureInput::declared(
            history.target,w,h,gfx::PixelFormat::RGBA16F));
        } // optional object-velocity rendering

    } // existing velocity target/depth gate
    } // previous camera velocity eligibility
    // ALWAYS produce current-frame coverage after the velocity phase,
    // including its history-seeding and RGBA16F-unavailable cases.
    renderCurrentFrameReactiveMask(post,history,sceneDepth,w,h);
    history.previous = std::move(current);
    history.previousDeformed = std::move(currentDeformed);
}

void Renderer3D::resolvePrisma() {
    closeSunVsmColour();
    if(dev_)checkGpuDevice(*dev_);
    if (!post_) {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        markupReactiveRequest_={};
#endif
        sceneDepthConsumer_={};resolvedDepthSource_={};
        sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackPrepared_=false;
        objectMotionStats_ = {};
        objectMotionStats_.reactiveCallbacksDropped =
            static_cast<uint32_t>(motionReactiveDraws_.size());
        motionReactiveDraws_.clear();
        displayDraws_.clear();
        closeSections();
        staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
        checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
        return;
    }
    PostProcess* post = post_;
    section("post.motion");
    auto displayDraws=std::move(displayDraws_);displayDraws_.clear();
    const auto displayDepth=resolvedDepthSource_;
    post_ = nullptr;
    dev_->endPass();
    if(sunVsmFeedbackPrepared_&&sunVsmReceiverFeedback_&&resolvedDepthSource_.valid()){
        section("shadow.vsmReceiverFeedback");
        sunVsmReceiverFeedback_->capture(resolvedDepthSource_,viewProj_,camPos_);
        section("post.motion");
    }
    if(sunVsmSecondaryFeedbackPrepared_&&sunVsmSecondaryFeedback_&&resolvedDepthSource_.valid()&&
       sunVsmSecondaryFeedbackAudience_.layers==visibilityMask_){
        section("shadow.vsmSecondaryFeedback");
        sunVsmSecondaryFeedback_->capture(resolvedDepthSource_,viewProj_,camPos_);
        section("post.motion");
    }
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackPrepared_=false;
    if(localVsmFeedbackPrepared_&&localVsmFeedback_&&resolvedDepthSource_.valid()){
        section("shadow.localVsmReceiverFeedback");
        localVsmFeedback_->capture(resolvedDepthSource_,viewProj_);
        section("post.motion");
    }
    localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFeedbackEpoch_=0;
    sunVsmFeedbackPrepared_=false;sunVsmFeedbackEpoch_=0;
    auto depthConsumer=std::move(sceneDepthConsumer_);
    sceneDepthConsumer_={};
    if(depthConsumer&&resolvedDepthSource_.valid())depthConsumer(*dev_,resolvedDepthSource_,viewProj_,camPos_);
    resolvedDepthSource_={};
    // The actual main callbacks have encoded by now. Always report an
    // empty set as well, so switching back to fallback invalidates history.
    post->acceptStaticSurfaceHistory(staticSurfaceFrame_.keys(),
        staticSurfaceFrame_.complete()&&(!staticSurfacePost_||staticSurfacePost_==post));
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    const auto checkedPlan=checkedReceiverFrame_.plan();
    post->acceptCheckedSurfaceReceiverFrame(checkedPlan,
        !checkedPlan.valid()||(checkedReceiverFrame_.complete()&&checkedReceiverPost_==post&&checkedModelMacroReceiversComplete()));
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    renderObjectMotionVectors(*post);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markupReactiveRequest_={};
#endif
    PostFrame f{viewProj_, camPos_, lighting,
                sceneW_ > 0 ? sceneW_ : dev_->framebufferWidth(),
                sceneH_ > 0 ? sceneH_ : dev_->framebufferHeight(),
                quality_ != ShadowQuality::Off ? shadowMap_ : gfx::TextureHandle{},
                lightViewProj_,
                cam_.ortho ? -200.0f : cam_.zNear,
                cam_.ortho ? 1000.0f : cam_.zFar, cam_.ortho};
    auto skyView=cam_.view();
    for(int row=0;row<3;++row)skyView.at(row,3)=0.f;
    f.relativeViewProj=cam_.proj(f.height>0?float(f.width)/float(f.height):1.f,
                                dev_->info().clipDepthZeroToOne)*skyView;
    f.hasRelativeViewProj=true;
    f.forwardModelReflections = ssrThisFrame_ && modelReflections() && hdrFrame_ && traceActive();
    f.macroTemporal=macroTemporalStamp_;
    f.macroRigidMotion=macroRigidMotion_;
    f.macroReceivers=macroReceiverFrame_;
    // Use the actually submitted logical tier, not authored cap or a
    // requested quality. This does not claim per-pixel GPU visibility.
    uint8_t focusTier=0;
    for(uint8_t tier=1;tier<=3;++tier)if(macroDetailDraws_[tier])focusTier=tier;
    if(focusTier&&!cam_.obliqueClip&&f.width>0&&f.height>0){
        const auto projection=cam_.proj(float(f.width)/float(f.height),dev_->info().clipDepthZeroToOne);
        const auto targetView=cam_.view()*float4{cam_.target.x,cam_.target.y,cam_.target.z,1.f};
        f.macroFocus={focusTier,-targetView.z,std::abs(projection.at(1,1)),cam_.ortho,true};
    }
    section("post");
    post->resolve(*dev_, postOut_, f);
    macroReceiverFrame_={};macroReceiverSources_.clear();
    section("display");
    gfx::TextureInfo outputInfo{};
    int outputW=f.width,outputH=f.height;
    if(postOut_.colorTarget.valid() && dev_->textureInfo(postOut_.colorTarget,outputInfo)) {
        outputW=outputInfo.width;outputH=outputInfo.height;
    } else if(!postOut_.colorTarget.valid()) {
        outputW=dev_->framebufferWidth();outputH=dev_->framebufferHeight();
    }
    for(auto& draw:displayDraws)draw(*dev_,displayDepth,outputW,outputH);
    motionReactiveDraws_.clear();
    displayDraws_.clear();
    hdrFrame_ = false;
    closeSections();
}

float3 Renderer3D::lodDebugColor(float level) { return lodDebugPaletteColor(level); }

// Distinct, stable high-contrast colour for each draw call. Instanced draws
// intentionally consume one ID, not one ID per instance.
float4 Renderer3D::drawCallDebugColor(uint32_t drawId) {
    const float h = std::fmod(float(drawId) * 0.61803398875f, 1.0f) * 6.0f;
    const float x = 0.76f * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
    float r = 0, g = 0, b = 0;
    if (h < 1) { r = .76f; g = x; }
    else if (h < 2) { r = x; g = .76f; }
    else if (h < 3) { g = .76f; b = x; }
    else if (h < 4) { g = x; b = .76f; }
    else if (h < 5) { r = x; b = .76f; }
    else { r = .76f; b = x; }
    return {r + .17f, g + .17f, b + .17f, 1.0f};
}

void Renderer3D::cpuSection(const char* name) {
    const auto now = std::chrono::steady_clock::now();
    if (sectionName_) renderSections_.push_back({sectionName_, std::chrono::duration<double, std::milli>(now - sectionStart_).count()});
    sectionName_ = name; sectionStart_ = now;
}
void Renderer3D::section(const char* name) {
    cpuSection(name);
    if (dev_) dev_->setGpuPassLabel(name);
}
void Renderer3D::closeSections() {
    section(nullptr);
    if (dev_) dev_->setGpuPassLabel("frame");
    double total = 0; for (const auto& s : renderSections_) total += s.ms;
    static const double slow = [] { const char* e = std::getenv("AIVERSE_RENDER_SLOW_MS"); const double v = e ? std::atof(e) : 100.0; return v > 0 ? v : 100.0; }();
    if (total < slow) return;
    std::string line;
    char buf[96];
    for (const auto& s : renderSections_) if (s.ms >= 1.0) { std::snprintf(buf, sizeof buf, "%s%s %.1f", line.empty() ? "" : " | ", s.name, s.ms); line += buf; }
#ifdef __EMSCRIPTEN__
    // Emscripten maps stderr to console.error. Frame timings are profiler output.
    std::FILE* timingStream = stdout;
#else
    std::FILE* timingStream = stderr;
#endif
    std::fprintf(timingStream, "[render] slow frame: %.1f ms CPU in render/resolve: %s\n", total, line.c_str());
}
void Renderer3D::retireRippleAtlas(){
    rippleAtlasBinding_=false;
    rippleAtlasTexture_={};rippleCullMask_={};rippleAtlasRanges_.clear();
    rippleSelectionTexture_={};rippleSelectionSource_={};rippleSelectionRows_.clear();
}
void Renderer3D::destroyRippleAtlasPoolAfterIdle(){
    retireRippleAtlas();
    for(auto& texture:rippleAtlasPool_){
        if(texture.valid())dev_->destroyTexture(texture);
        texture={};
    }
    rippleAtlasPoolStates_={};
    for(auto& slot:rippleCullSlots_){
        if(slot.rows.valid())dev_->destroyBuffer(slot.rows);
        if(slot.mask.valid())dev_->destroyTexture(slot.mask);
        slot={};
    }
    if(rippleGpuCullKernel_.valid())dev_->destroyCompute(rippleGpuCullKernel_);
    rippleGpuCullKernel_={};rippleGpuCullRequested_=rippleGpuCullShader_=false;
    for(auto& slot:rippleSelectionSlots_){
        if(slot.events.valid())dev_->destroyBuffer(slot.events);
        if(slot.rows.valid())dev_->destroyBuffer(slot.rows);
        if(slot.source.valid())dev_->destroyTexture(slot.source);
        if(slot.selected.valid())dev_->destroyTexture(slot.selected);
        slot={};
    }
    if(rippleSelectionKernel_.valid())dev_->destroyCompute(rippleSelectionKernel_);
    rippleSelectionKernel_={};rippleSelectionRequested_=rippleSelectionShader_=false;
    rippleSchedulerMode_=RippleSchedulerMode::Auto;rippleSchedulerAccepted_=false;rippleSchedulerLoad_={};
    for(const auto& pending:rippleFeedbackPending_)dev_->gpuScopeTimingRouter().cancel(pending.tag);
    rippleFeedbackPending_.clear();rippleFeedback_.clear();rippleFeedbackEnabled_=false;
}
void Renderer3D::materializeDeferredRipplePacket(DrawItem& item){
    if(!item.rippleSelection.deferred)return;
    const auto packet=resolveDeferredRipplePacket(item.rippleSelection);
    for(size_t i=0;i<16;++i){
        const auto& r=packet.rings[i];const auto& s=packet.shapes[i];
        item.waterRipples[i]={r[0],r[1],r[2],r[3]};
        item.waterWakeShapes[i]={s[0],s[1],s[2],s[3]};
    }
    item.rippleSelection.deferred=false;
    ++rippleAtlasStats_.cpuFallbackPackets;
}
void Renderer3D::materializeDeferredRipplePackets(bool preserveGpuRows){
    for(size_t i=0;i<items_.size();++i){
        if(!items_[i].rippleSelection.deferred)continue;
        if(preserveGpuRows&&rippleSelectionTexture_.valid()&&i<rippleSelectionRows_.size()&&rippleSelectionRows_[i]){
            ++rippleAtlasStats_.cpuDeferredPackets;
            continue;
        }
        materializeDeferredRipplePacket(items_[i]);
    }
}
void Renderer3D::pollRippleFeedback(){
    if(!rippleFeedbackEnabled_)return;
    rippleFeedback_.advance();
    auto& router=dev_->gpuScopeTimingRouter();router.poll(*dev_);
    for(size_t i=0;i<rippleFeedbackPending_.size();){
        const auto p=rippleFeedbackPending_[i];
        const auto sample=router.take(p.tag);
        if(sample){
            if(sample->valid&&RippleFeedbackHistory::validMs(sample->milliseconds))
                rippleFeedback_.record(p.key,true,p.cpuEncodeMs+sample->milliseconds,p.epoch);
        }else if(rippleFeedback_.epoch()-p.epoch<=240){++i;continue;}
        else router.cancel(p.tag);
        rippleFeedbackPending_.erase(rippleFeedbackPending_.begin()+i);
    }
}
bool Renderer3D::prepareNereidDualReflectionPipeline(gfx::PixelFormat format){
    // Needed this frame only during a dual transition; prepared (not used) as soon as a tagged water
    // surface has been reflected, so the asynchronous Metal HDR variant is ready when one starts.
    const bool wanted=waterGovernorBudget_.reflectionSecondaryDivisor!=0;
    nereidDualReflectionWarm_=false;
    if((!wanted&&!nereidTaggedReflectionSeen_)||!dev_->gpuHealthy()||
       dev_->info().backend!=gfx::Backend::Metal||dev_->maxFragmentTextureSlots()<8||
       rippleAtlasRequested_||drawCallDebug_||studioDebugMode_!=0||std::getenv("AIVERSE_NEREID_DIAGNOSTIC"))return false;
    if(!nereidDualReflectionAttempted_){
        nereidDualReflectionAttempted_=true;
        const std::string prefix="#define AIVERSE_NEREID_DUAL_REFLECTION 1\n";
        const std::string fs=prefix+shaders::kLitFS,msl=prefix+shaders::kLitMSL;
        gfx::ShaderDesc desc;desc.glslVertex=shaders::kLitVS;desc.glslFragment=fs.c_str();desc.msl=msl.c_str();
        desc.uniformSlots=3;desc.textureSlots=8;desc.requireLinkedProgram=true;desc.label="NEREID dual fresh reflection";
        nereidDualReflectionShader_=dev_->createShader(desc);
        if(nereidDualReflectionShader_.valid()){
            gfx::PipelineDesc mp;mp.shader=nereidDualReflectionShader_;
            mp.attrs[0]={0,gfx::VertexFormat::Float3,0};mp.attrs[1]={1,gfx::VertexFormat::Float3,12};
            mp.attrs[2]={2,gfx::VertexFormat::UByte4N,24};mp.attrCount=3;mp.stride=sizeof(MeshVertex);
            mp.indexType=gfx::IndexType::UInt32;mp.blend=gfx::BlendMode::Alpha;mp.depthWrite=false;
            nereidDualReflectionPipe_=dev_->createPipeline(mp);
            if(!nereidDualReflectionPipe_.valid()){dev_->destroyShader(nereidDualReflectionShader_);nereidDualReflectionShader_={};}
        }
    }
    nereidDualReflectionWarm_=nereidDualReflectionPipe_.valid()&&
        dev_->warmPipelineColorStatus(nereidDualReflectionPipe_,format)==gfx::Device::PipelineColorWarmStatus::Ready;
    return wanted&&nereidDualReflectionWarm_;
}
void Renderer3D::resolveNereidMobilePrograms(gfx::PixelFormat format){
    if(!nereidMobilePending_&&!nereidLitePending_)return;
    using S=gfx::Device::PipelineColorWarmStatus;
    const auto dropLite=[&]{
        if(mobileLitePipe_.valid())dev_->destroyPipeline(mobileLitePipe_);
        if(mobileLiteShader_.valid())dev_->destroyShader(mobileLiteShader_);
        mobileLitePipe_={};mobileLiteShader_={};nereidLitePending_=false;
    };
    if(nereidMobilePending_){
        const S status=dev_->warmPipelineColorStatus(mobileBlendPipe_,format);
        if(status==S::Pending)return; // draws of a pending program are skipped; the lite check waits too
        nereidMobilePending_=false;
        if(status==S::Failed){
            // Same order as the eager selection: drop the LOD experiments first, then the mobile program.
            dev_->destroyPipeline(mobileBlendPipe_);dev_->destroyShader(mobileBlendShader_);
            mobileBlendPipe_={};mobileBlendShader_={};
            dropLite();
            if(mobileWaveLod_||mobileOpticsLod_){
                std::fprintf(stderr,"[nereid] wave/optics LOD program failed to build; using full waves and optics\n");
                mobileWaveLod_=mobileOpticsLod_=false;
                const std::string fs=std::string("#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n")+nereidMobileBaseShader_.glslFragment;
                auto desc=nereidMobileBaseShader_;desc.glslFragment=fs.c_str();
                desc.requireLinkedProgram=true; // failure path only: one blocking build
                mobileBlendShader_=dev_->createShader(desc);
                if(mobileBlendShader_.valid()){
                    auto mp=nereidMobilePipeDesc_;mp.shader=mobileBlendShader_;
                    mobileBlendPipe_=dev_->createPipeline(mp);
                    if(!mobileBlendPipe_.valid()){dev_->destroyShader(mobileBlendShader_);mobileBlendShader_={};}
                }
            }
            if(!mobileBlendPipe_.valid())
                std::fprintf(stderr,"[nereid] mobile water program failed to build; using the ordinary blend pipeline\n");
            return;
        }
    }
    if(nereidLitePending_){
        const S status=dev_->warmPipelineColorStatus(mobileLitePipe_,format);
        if(status==S::Pending)return;
        nereidLitePending_=false;
        if(status==S::Failed){
            std::fprintf(stderr,"[nereid] mobile lite program failed to build; using the mobile program\n");
            dropLite();
        }
    }
}

void Renderer3D::prepareRippleAtlas(gfx::PixelFormat targetFormat){
    retireRippleAtlas();
    rippleAtlasStats_={};rippleAtlasStats_.requested=rippleAtlasRequested_;
    rippleAtlasStats_.gpuCullRequested=rippleGpuCullRequested_;
    rippleAtlasStats_.gpuCullFallback=rippleGpuCullRequested_;
    rippleAtlasStats_.gpuSelectionRequested=rippleSelectionRequested_;
    rippleAtlasStats_.gpuSelectionFallback=rippleSelectionRequested_;
    rippleAtlasStats_.schedulerMode=rippleSchedulerMode_;
    rippleAtlasStats_.schedulerLoad=rippleSchedulerLoad_;
    pollRippleFeedback();
    rippleAtlasStats_.feedbackEnabled=rippleFeedbackEnabled_;
    rippleAtlasStats_.feedbackPending=uint32_t(rippleFeedbackPending_.size());
    RippleSchedulerInput initial{};
    initial.mode=rippleSchedulerMode_;initial.accepted=rippleSchedulerAccepted_;
    initial.available=false;initial.load=rippleSchedulerLoad_;
    rippleAtlasStats_.scheduler=chooseRippleScheduler(initial);
    for(auto texture:rippleAtlasPool_)if(texture.valid())
        rippleAtlasStats_.residentBytes+=uint64_t(NereidRippleAtlas::width)*NereidRippleAtlas::maxRows*sizeof(NereidRippleTexel);
    if(!rippleAtlasRequested_){materializeDeferredRipplePackets(false);return;}
    if(!rippleAtlasPipe_.valid()||!mobileSingleCompare()||drawCallDebug_||studioDebugMode_!=0||
       items_.size()>NereidRippleAtlas::maxDrawItems||
       (targetFormat!=gfx::PixelFormat::RGBA8&&targetFormat!=gfx::PixelFormat::RGBA16F)){
        rippleAtlasStats_.fallback=true;materializeDeferredRipplePackets(false);return;
    }
    if(dev_->warmPipelineColorStatus(rippleAtlasPipe_,targetFormat)!=gfx::Device::PipelineColorWarmStatus::Ready){
        rippleAtlasStats_.fallback=true;materializeDeferredRipplePackets(false);return;
    }
    // Compute first, then construct only CPU packets not admitted by it.
    if(rippleSelectionShader_)prepareRippleGpuSelection();
    materializeDeferredRipplePackets(true);
    const auto fallback=[&](){
        materializeDeferredRipplePackets(false);
        retireRippleAtlas();
        rippleAtlasStats_.cpuDeferredPackets=0;
        rippleAtlasStats_.gpuSelectionFallback=rippleSelectionRequested_;
        if(rippleAtlasStats_.scheduler.gpu){
            rippleAtlasStats_.scheduler.gpu=false;
            rippleAtlasStats_.scheduler.reason=RippleSchedulerReason::DispatchFailed;
        }
        rippleAtlasStats_.fallback=true;
    };
    NereidRippleAtlas atlas;
    rippleAtlasRanges_.resize(items_.size());
    for(size_t i=0;i<items_.size();++i){
        const auto& it=items_[i];
        if(it.color.w>=.99f||!(it.flags&kDrawWaterSurface)||!it.waterFlow.validForReplay())continue;
        if(rippleSelectionTexture_.valid()&&i<rippleSelectionRows_.size()&&rippleSelectionRows_[i])continue;
        if(!atlas.append(it.waterRipples,it.waterWakeShapes,rippleAtlasRanges_[i])){
            fallback();return;
        }
    }
    if(!atlas.eventCount()){
        if(rippleSelectionTexture_.valid()){
            // GPU-only views do not allocate/upload a redundant CPU atlas.
            rippleAtlasTexture_=white_;
            rippleAtlasStats_.prepared=true;
        }else rippleAtlasRanges_.clear();
        return;
    }
    const auto submission=dev_->gpuSubmissionFence();
    const auto completed=dev_->gpuCompletedFence();
    const auto& pixels=atlas.texels();
    const auto chosen=selectRippleAtlasSlot(rippleAtlasPoolStates_,pixels,submission,completed);
    if(!dev_->gpuHealthy()||chosen.slot>=rippleAtlasPool_.size()){
        ++rippleAtlasStats_.poolBusy;fallback();return;
    }
    auto& slot=rippleAtlasPoolStates_[chosen.slot];
    auto& texture=rippleAtlasPool_[chosen.slot];
    if(chosen.unchanged){
        // Read-only sharing is safe even if a different camera in the
        // current frame already sampled this exact immutable payload.
        slot.fence=std::max(slot.fence,submission);
        ++rippleAtlasStats_.unchangedHits;
    }else{
        if(!texture.valid()){
            gfx::TextureDesc td{};td.width=int(NereidRippleAtlas::width);
            td.height=int(NereidRippleAtlas::maxRows);
            td.format=gfx::PixelFormat::RGBA32F;td.filter=gfx::Filter::Nearest;
            td.label="NEREID persistent ripple atlas slot";
            texture=dev_->createTexture(td);
            if(!texture.valid()){fallback();return;}
            slot.allocated=true;slot.valid=false;
            ++rippleAtlasStats_.allocations;
            rippleAtlasStats_.residentBytes+=uint64_t(td.width)*td.height*sizeof(NereidRippleTexel);
        }else ++rippleAtlasStats_.reuses;
        const auto spans=rippleAtlasDirtySpans(slot,pixels);
        // Claim the submission BEFORE the first write. On a partial failure
        // never publish the slot, never reuse until completion, and force a
        // full upload of the next active prefix.
        slot.fence=submission;slot.valid=false;
        for(const auto& span:spans){
            gfx::TextureUploadDesc upload{};
            upload.x=int(span.x);upload.y=int(span.y);upload.width=int(span.width);upload.height=1;
            upload.rowPitchBytes=int(span.width*sizeof(NereidRippleTexel));
            upload.data=pixels.data()+size_t(span.y)*NereidRippleAtlas::width+span.x;
            if(!dev_->updateTextureRegion(texture,upload)){
                ++rippleAtlasStats_.uploadFailures;fallback();return;
            }
            ++rippleAtlasStats_.uploadRegions;
            rippleAtlasStats_.textureBytes+=uint64_t(upload.rowPitchBytes);
        }
        slot.shadow=pixels;slot.valid=true;
    }
    rippleAtlasTexture_=texture;
    rippleAtlasStats_.prepared=true;rippleAtlasStats_.events=atlas.eventCount();
    rippleAtlasStats_.uniquePackets=atlas.uniquePackets();
    if(!rippleSelectionShader_)prepareRippleGpuCull(atlas.eventCount());
}
void Renderer3D::prepareRippleGpuSelection(){
    if(!rippleSelectionShader_||!dev_->gpuHealthy()||items_.empty()||items_.size()>kRippleSelectionMaxDraws)return;
    const auto submission=dev_->gpuSubmissionFence(),completed=dev_->gpuCompletedFence();
    if(!submission||completed>=submission)return;
    std::shared_ptr<const NereidRippleSelectionSource> source;
    std::vector<NereidRippleSelectionRow> rows(items_.size());
    std::vector<uint8_t> admitted(items_.size());
    uint32_t selectedRows=0,totalBudget=0,deferredRows=0;
    for(size_t i=0;i<items_.size();++i){
        const auto& it=items_[i];const auto& query=it.rippleSelection;
        if(it.color.w>=.99f||!(it.flags&kDrawWaterSurface)||!it.waterFlow.validForReplay()||!query.valid())continue;
        if(!source){if(!validRippleSelectionSource(*query.source))continue;source=query.source;}
        if(source!=query.source)continue; // a second scene source stays on CPU atlas
        rows[i]=query.row;admitted[i]=1;++selectedRows;
        totalBudget+=query.row.bodyBudget[2];deferredRows+=query.deferred;
    }
    RippleSelectionSlot* slot=nullptr;
    for(auto& s:rippleSelectionSlots_)if(!s.fence||(completed&&s.fence<=completed)){slot=&s;break;}
    // Count exact material-group queries, not repeated sectors. This is
    // an estimate of useful CPU work avoided, not a timing measurement.
    std::set<std::tuple<std::array<double,4>,std::array<uint32_t,4>>> unique;
    for(size_t i=0;i<items_.size();++i)if(admitted[i]){
        const auto& q=items_[i].rippleSelection;
        unique.emplace(q.exactBounds,q.row.bodyBudget);
    }
    RippleSchedulerInput workload{};
    workload.mode=rippleSchedulerMode_;workload.accepted=rippleSchedulerAccepted_;
    workload.available=true;workload.slotAvailable=slot!=nullptr;
    workload.events=source?uint32_t(source->events.size()):0;
    workload.uniqueQueries=uint32_t(unique.size());workload.eligibleRows=selectedRows;
    workload.dispatchRows=uint32_t(rows.size());workload.load=rippleSchedulerLoad_;
    const auto baseline=chooseRippleScheduler(workload);
    const RippleFeedbackKey feedbackKey{workload.events,workload.uniqueQueries,selectedRows,workload.dispatchRows,totalBudget};
    // Only compare like-for-like: all selected rows must be deferred, so
    // a CPU probe measures the same work that GPU selection replaces.
    const bool feedbackEligible=rippleFeedbackEnabled_&&selectedRows&&deferredRows==selectedRows&&
        (rippleSchedulerMode_==RippleSchedulerMode::Adaptive||rippleSchedulerMode_==RippleSchedulerMode::Auto);
    const auto feedbackChoice=rippleFeedback_.choose(feedbackKey,baseline,feedbackEligible);
    const auto decision=feedbackChoice.decision;
    rippleAtlasStats_.scheduler=decision;
    rippleAtlasStats_.feedbackCpuSamples=feedbackChoice.cpuSamples;
    rippleAtlasStats_.feedbackGpuSamples=feedbackChoice.gpuSamples;
    rippleAtlasStats_.feedbackCpuMs=feedbackChoice.cpuMs;
    rippleAtlasStats_.feedbackGpuCostMs=feedbackChoice.gpuCostMs;
    rippleAtlasStats_.schedulerUniqueQueries=workload.uniqueQueries;
    rippleAtlasStats_.schedulerEligibleRows=selectedRows;
    rippleAtlasStats_.schedulerDispatchRows=workload.dispatchRows;
    if(!decision.gpu||!source||!slot){
        if(feedbackEligible&&baseline.gpu){
            const auto start=std::chrono::steady_clock::now();
            for(size_t i=0;i<items_.size();++i)if(admitted[i])materializeDeferredRipplePacket(items_[i]);
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            rippleFeedback_.record(feedbackKey,false,ms,rippleFeedback_.epoch());
        }
        return;
    }
    // If any subsequent allocation/encode is refused, preserve its reason.
    rippleAtlasStats_.scheduler.gpu=false;
    rippleAtlasStats_.scheduler.reason=RippleSchedulerReason::DispatchFailed;
    auto allocBuffer=[&](gfx::BufferHandle& buffer,size_t size,const char* label){
        if(buffer.valid())return true;
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.usage=gfx::Usage::Dynamic;bd.size=size;bd.label=label;
        buffer=dev_->createBuffer(bd);return buffer.valid();
    };
    if(!allocBuffer(slot->events,kRippleSelectionMaxEvents*sizeof(NereidRippleSelectionEvent),"NEREID complete source events")||
       !allocBuffer(slot->rows,kRippleSelectionMaxDraws*sizeof(NereidRippleSelectionRow),"NEREID selection queries"))return;
    if(!slot->source.valid()){
        gfx::TextureDesc td{};td.width=256;td.height=2;td.format=gfx::PixelFormat::RGBA32F;
        td.filter=gfx::Filter::Nearest;td.label="NEREID source event data";slot->source=dev_->createTexture(td);
        if(!slot->source.valid())return;
    }
    if(!slot->selected.valid()){
        gfx::TextureDesc td{};td.width=kRippleSelectionWidth;td.height=kRippleSelectionRows;
        td.format=gfx::PixelFormat::RGBA16F;td.filter=gfx::Filter::Nearest;td.storage=true;td.renderTarget=true;
        td.label="NEREID GPU Top-K indices";slot->selected=dev_->createTexture(td);
        if(!slot->selected.valid())return;
    }
    slot->fence=submission;
    const auto eventBytes=source->events.size()*sizeof(NereidRippleSelectionEvent),rowBytes=rows.size()*sizeof(rows[0]);
    const auto encodeStart=std::chrono::steady_clock::now();
    // Scope includes uploads and compute, not just command submission.
    // RAII closes on every error path. Unsupported/overlapping timing
    // requests return zero and must not generate a fabricated sample.
    struct FeedbackScope {
        gfx::Device& d;uint64_t tag=0;
        ~FeedbackScope(){if(tag){d.endGpuScope();d.gpuScopeTimingRouter().cancel(tag);}}
        uint64_t finish(){if(tag)d.endGpuScope();const auto out=tag;tag=0;return out;}
    } timing{*dev_,0};
    if(feedbackEligible&&baseline.gpu&&rippleFeedbackPending_.size()<8)
        timing.tag=dev_->gpuScopeTimingRouter().begin(*dev_);
    if(!dev_->updateStorageBufferChecked(slot->events,source->events.data(),eventBytes)||
       !dev_->updateStorageBufferChecked(slot->rows,rows.data(),rowBytes))return;
    std::array<NereidRippleTexel,512> texels{};
    for(size_t i=0;i<source->events.size();++i){texels[i*2]=source->events[i].ring;texels[i*2+1]=source->events[i].shape;}
    gfx::TextureUploadDesc upload{};upload.width=256;upload.height=2;upload.rowPitchBytes=256*sizeof(NereidRippleTexel);upload.data=texels.data();
    if(!dev_->updateTextureRegion(slot->source,upload))return;
    rippleAtlasStats_.gpuSelectionUploadBytes=eventBytes+rowBytes+sizeof(texels);
    if(!dispatchNereidRippleSelection(*dev_,rippleSelectionKernel_,slot->events,slot->rows,slot->selected,
            uint32_t(rows.size()),uint32_t(source->events.size())))return;
    const auto timingTag=timing.finish();
    if(timingTag){
        const double encodeMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-encodeStart).count();
        rippleFeedbackPending_.push_back({timingTag,rippleFeedback_.epoch(),feedbackKey,encodeMs});
        rippleAtlasStats_.feedbackPending=uint32_t(rippleFeedbackPending_.size());
    }
    rippleSelectionTexture_=slot->selected;rippleSelectionSource_=slot->source;rippleSelectionRows_=std::move(admitted);
    rippleAtlasStats_.gpuSelectionEncoded=true;rippleAtlasStats_.gpuSelectionFallback=false;
    rippleAtlasStats_.scheduler=decision;
    rippleAtlasStats_.gpuSelectionRows=selectedRows;rippleAtlasStats_.gpuSelectionEvents=uint32_t(source->events.size());
}
void Renderer3D::prepareRippleGpuCull(uint32_t eventCount){
    if(!rippleGpuCullRequested_)return;
    // The widened optics Gaussian needs a separate conservative support bound.
    // Unknown/cascade/non-translation bounds never enter the culling path.
    if(!rippleGpuCullShader_||mobileOpticsLod_||!dev_->gpuHealthy())return;
    const auto submission=dev_->gpuSubmissionFence(),completed=dev_->gpuCompletedFence();
    if(!submission||completed>=submission||items_.empty()||items_.size()>kRippleCullMaxDraws)return;
    std::vector<NereidRippleCullRow> rows(items_.size());
    uint32_t certified=0;
    for(size_t i=0;i<items_.size();++i){
        const auto& it=items_[i];const auto range=rippleAtlasRanges_[i];
        auto& row=rows[i];row.range={range.first,range.count,0,0};
        if(!range.count||!it.waterBounds.valid||!(it.flags&kDrawWaterSurface)||
           (it.flags&kDrawNereidCascade))continue;
        bool translation=true;
        for(int r=0;r<4;++r)for(int c=0;c<4;++c){
            const auto v=it.model.at(r,c);
            if(!std::isfinite(v)||( !(c==3&&r<3) && v!=(r==c?1.f:0.f)))translation=false;
        }
        if(!translation)continue;
        const auto& b=it.waterBounds;
        const float x0=b.lo.x+it.model.at(0,3),z0=b.lo.z+it.model.at(2,3);
        const float x1=b.hi.x+it.model.at(0,3),z1=b.hi.z+it.model.at(2,3);
        if(!std::isfinite(x0)||!std::isfinite(z0)||!std::isfinite(x1)||!std::isfinite(z1)||
           x0>x1||z0>z1||std::max({std::abs(x0),std::abs(z0),std::abs(x1),std::abs(z1)})>99999.f)continue;
        row.bounds={x0-.25f,z0-.25f,x1+.25f,z1+.25f};row.range[2]=1;++certified;
    }
    if(!certified)return;
    RippleCullSlot* slot=nullptr;
    for(auto& s:rippleCullSlots_){
        if(s.rows.valid())rippleAtlasStats_.gpuCullResidentBytes+=uint64_t(kRippleCullMaxDraws)*sizeof(NereidRippleCullRow);
        if(s.mask.valid())rippleAtlasStats_.gpuCullResidentBytes+=uint64_t(kRippleCullWidth)*kRippleCullRows*8;
        if(!slot&&(!s.fence||(completed&&s.fence<=completed)))slot=&s;
    }
    if(!slot)return;
    if(!slot->rows.valid()){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.usage=gfx::Usage::Dynamic;
        bd.size=size_t(kRippleCullMaxDraws)*sizeof(NereidRippleCullRow);bd.label="NEREID ripple cull rows";
        slot->rows=dev_->createBuffer(bd);
        if(!slot->rows.valid())return;
        rippleAtlasStats_.gpuCullResidentBytes+=bd.size;
    }
    if(!slot->mask.valid()){
        gfx::TextureDesc td{};td.width=kRippleCullWidth;td.height=kRippleCullRows;
        td.format=gfx::PixelFormat::RGBA16F;td.filter=gfx::Filter::Nearest;td.storage=true;td.renderTarget=true;
        td.label="NEREID ripple cull mask";
        slot->mask=dev_->createTexture(td);
        if(!slot->mask.valid())return;
        rippleAtlasStats_.gpuCullResidentBytes+=uint64_t(td.width)*td.height*8;
    }
    slot->fence=submission;
    const size_t bytes=rows.size()*sizeof(rows[0]);
    if(!dev_->updateStorageBufferChecked(slot->rows,rows.data(),bytes))return;
    rippleAtlasStats_.gpuCullInputBytes=bytes;
    if(!dispatchNereidRippleCull(*dev_,rippleGpuCullKernel_,slot->rows,rippleAtlasTexture_,slot->mask,
                               uint32_t(rows.size()),eventCount))return;
    rippleCullMask_=slot->mask;
    rippleAtlasStats_.gpuCullEncoded=true;rippleAtlasStats_.gpuCullFallback=false;
    rippleAtlasStats_.gpuCullRows=uint32_t(rows.size());rippleAtlasStats_.gpuCullCertifiedRows=certified;
}
bool Renderer3D::bindMeshDrawState(const DrawItem& it) {
    if(!it.waterFlow.validForReplay())return false;
    DrawUniforms u{};
    std::memcpy(u.model, it.model.m, sizeof u.model);
    u.color[0] = it.color.x; u.color[1] = it.color.y; u.color[2] = it.color.z; u.color[3] = it.color.w;
    // Shader -1: reflective NEREID water. -2: NEREID water at a
    // different elevation than the single planar reflection texture.
    // Keep waves and SSR on secondary surfaces, but skip the wrong plane.
    const bool markedWater=(it.flags & kDrawWaterSurface)!=0;
    const bool otherPlane=markedWater && reflectionPlaneValid_ &&
        !sameWaterReflectionPlane(
            it.model.transformPoint((it.mesh->boundsMin+
                                     it.mesh->boundsMax)*0.5f).y,
            reflectionPlaneY_);
    u.params[0] = markedWater ?
                  ((it.flags & kDrawNereidCascade) ? -3.f :
                   (otherPlane ? -2.f : -1.f)) :
                  ((it.flags & kDrawUnlit) ? 1.f : 0.f);
    // Fractional tags retain the original reflection/cascade thresholds.
    // Only the opt-in GLES low-shadow shader interprets the extra marker.
    if(markedWater && !(it.flags&kDrawNereidCascade) && it.waterBounds.valid &&
       it.waterIndexCount && it.color.w<0.99f && (nereidWaveLodActive()||nereidOpticsLodActive()))
        u.params[0]-=nereidWaterMarker(waterGovernorBudget_);
    u.params[1] = it.specular;
    u.params[2] = (it.flags & kDrawNoReceiveShadow) ? 0.f : 1.f;
    // Lit U0 receive-shadow lane is a threshold, not a multiplier.
    // 2..3 explicitly tags the centered fine disc vertex transform while
    // preserving receive-shadow semantics and the compact/legacy ABI.
    if(markedWater&&it.waterDiscMorph>0.f&&u.params[2]>.5f)
        u.params[2]=2.f+it.waterDiscMorph;
    u.params[3] = it.emissive;
    std::memcpy(u.waterRipples,it.waterRipples.data(),sizeof u.waterRipples);
    std::memcpy(u.waterWakeShapes,it.waterWakeShapes.data(),sizeof u.waterWakeShapes);
    // The lite program stops at the first empty ripple slot (NereidMobileLite.h).
    if(packLiteRipples_)nereidPackActiveRipples(u.waterRipples,u.waterWakeShapes);
    std::memcpy(u.waterWind,&it.waterWind,sizeof u.waterWind);
    std::memcpy(u.waterHydraulics,&it.waterHydraulics,
                sizeof u.waterHydraulics);
    std::memcpy(u.waterRapidColor,&it.waterRapidColor,
                sizeof u.waterRapidColor);
    const bool localFlow=it.waterFlow.available();
    if(localFlow)std::memcpy(u.waterFlowRect,&it.waterFlow.rect,sizeof u.waterFlowRect);
    dev_->setTexture(6,localFlow?it.waterFlow.texture:white_);
    if (studioDebugMode_ == 2 || studioDebugMode_ == 4 || studioDebugMode_ == 9)
        u.params[0] = 10.0f + float(studioDebugMode_);
    if (drawCallDebug_) {
        const float4 c = drawCallDebugColor(++debugMainDrawId_);
        u.color[0] = c.x; u.color[1] = c.y; u.color[2] = c.z; u.color[3] = 1.0f;
        u.params[0] = 2.0f; // solid diagnostic output in GLSL and Metal
    }
    if(rippleAtlasBinding_){
        CompactRippleDrawUniforms compact{};
        std::memcpy(compact.model,u.model,sizeof u.model);
        std::memcpy(compact.color,u.color,sizeof u.color);
        std::memcpy(compact.params,u.params,sizeof u.params);
        const auto range=rippleAtlasRanges_[size_t(&it-items_.data())];
        compact.range[0]=float(range.first);compact.range[1]=float(range.count);
        if(rippleGpuCullShader_){
            compact.range[2]=rippleCullMask_.valid()?float(size_t(&it-items_.data())+1):0.f;
            dev_->setTexture(8,rippleCullMask_.valid()?rippleCullMask_:white_);
        }
        if(rippleSelectionShader_){
            const auto row=size_t(&it-items_.data());
            const bool selected=rippleSelectionTexture_.valid()&&row<rippleSelectionRows_.size()&&rippleSelectionRows_[row];
            compact.range[3]=selected?float(row+1):0.f;
            dev_->setTexture(8,rippleSelectionTexture_.valid()?rippleSelectionTexture_:white_);
            dev_->setTexture(9,rippleSelectionSource_.valid()?rippleSelectionSource_:white_);
            if(selected)++rippleAtlasStats_.gpuSelectionDraws;
        }
        std::memcpy(compact.waterWind,u.waterWind,sizeof u.waterWind);
        std::memcpy(compact.waterHydraulics,u.waterHydraulics,sizeof u.waterHydraulics);
        std::memcpy(compact.waterRapidColor,u.waterRapidColor,sizeof u.waterRapidColor);
        std::memcpy(compact.waterFlowRect,u.waterFlowRect,sizeof u.waterFlowRect);
        dev_->setTexture(7,rippleAtlasTexture_);
        dev_->setUniforms(0,&compact,sizeof compact);
        ++rippleAtlasStats_.draws;
        rippleAtlasStats_.uniformBytes+=sizeof compact;
        rippleAtlasStats_.legacyUniformBytes+=sizeof u;
    }else dev_->setUniforms(0, &u, sizeof u);
    return true;
}

bool Renderer3D::canBindMacroTileMesh(const macro::SelectedOpaqueCommand& cmd)const {
    if(cmd.kind!=macro::SelectedOpaqueKind::Mesh||!macro::validSelectedOpaqueCommand(cmd)||
       cmd.sourceSlot>=items_.size()||cmd.macroMode||cmd.instancePalette||
       cmd.pipeline!=litPipe_||cmd.cpu.instanceCount!=1||cmd.cpu.firstInstance||cmd.cpu.baseVertex)return false;
    const auto& it=items_[cmd.sourceSlot];
    return it.mesh&&it.color.w>=.99f&&!(it.flags&kDrawWaterSurface)&&
        !it.waterFlow.available()&&it.waterFlow.validForReplay()&&
        cmd.vertex==it.mesh->vb&&cmd.index==it.mesh->ib&&
        cmd.cpu.firstIndex==it.waterFirstIndex&&
        cmd.cpu.indexCount==(it.waterIndexCount?it.waterIndexCount:it.mesh->indexCount);
}

bool Renderer3D::initMacroTileMeshPipelines(){
    if(macroTileMeshAttempted_)
        return std::all_of(macroTileMeshPipes_.begin(),macroTileMeshPipes_.end(),[](auto p){return p.valid();});
    macroTileMeshAttempted_=true;
    for(unsigned i=0;i<3;++i){
        const auto pass=static_cast<macro::TileModelPass>(i+1);
        std::string vs=shaders::kLitVS,fs=shaders::kLitFS,msl=shaders::kLitMSL;
        if(!macro::injectTileMeshShaders(vs,fs,msl,pass))return false;
        gfx::ShaderDesc sd;
        sd.glslVertex=vs.c_str();sd.glslFragment=fs.c_str();sd.msl=msl.c_str();
        sd.uniformSlots=8;sd.textureSlots=7;sd.linearTarget=true;sd.label="MACRO tile lit mesh";
        const auto shader=dev_->createShader(sd);
        if(!shader.valid())return false;
        macroTileMeshShaders_[i]=shader;
        gfx::PipelineDesc pd;
        pd.shader=shader;pd.attrs[0]={0,gfx::VertexFormat::Float3,0};
        pd.attrs[1]={1,gfx::VertexFormat::Float3,12};
        pd.attrs[2]={2,gfx::VertexFormat::UByte4N,24};pd.attrCount=3;
        pd.stride=sizeof(MeshVertex);pd.indexType=gfx::IndexType::UInt32;
        pd.colorFormat=gfx::PixelFormat::RGBA32F;
        pd.colorAttachmentCount=i==0?1:2;pd.additionalColorFormats[0]=gfx::PixelFormat::RGBA32F;
        pd.label="MACRO tile lit mesh";
        const auto pipe=dev_->createPipeline(pd);
        if(!pipe.valid())return false;
        macroTileMeshPipes_[i]=pipe;
    }
    return true;
}

bool Renderer3D::bindMacroTileMesh(const macro::TileReplayContext& ctx,
                                  const macro::SelectedOpaqueCommand& cmd){
    if(!dev_||!macroTileActiveViewEpoch_||ctx.key.viewEpoch!=macroTileActiveViewEpoch_||
       ctx.key.fence!=dev_->gpuSubmissionFence()||!ctx.key.valid()||
       ctx.key.viewportWidth!=uint32_t(sceneW_)||ctx.key.viewportHeight!=uint32_t(sceneH_)||
       !macroSelectedCommands_.complete()||!hdrFrame_||!dev_->gpuHealthy()||
       drawCallDebug_||studioDebugMode_!=0||!canBindMacroTileMesh(cmd))return false;
    const bool native=ctx.phase==macro::TileReplayPhase::NativeCentre;
    const unsigned i=native?0u:ctx.phase==macro::TileReplayPhase::Base?1u:
        ctx.phase==macro::TileReplayPhase::Candidate?2u:3u;
    if(i>=3||(ctx.key.samplesPerAxis!=2&&ctx.key.samplesPerAxis!=4))return false;
    const uint32_t rate=native?1u:ctx.key.samplesPerAxis;
    macro::ScreenGrid grid;macro::ScreenTile tile;macro::ScreenTileRasterView raster;
    if(!macro::makeTileScreenGrid(ctx.key.viewportWidth,ctx.key.viewportHeight,rate,clipDepthZeroToOne(),grid)||
       !macro::makeScreenTile(grid.width,grid.height,ctx.key.tileId,rate,tile)||
       !macro::makeScreenTileRasterView(grid,tile,raster)||
       ctx.raster.tile.id!=tile.id||ctx.raster.tile.samplesPerAxis!=rate||
       ctx.raster.tile.x!=tile.x||ctx.raster.tile.y!=tile.y||
       ctx.raster.rasterWidth!=raster.rasterWidth||ctx.raster.rasterHeight!=raster.rasterHeight||
       !macroTileMeshPipes_[i].valid()||!dev_->setPipelineChecked(macroTileMeshPipes_[i]))return false;
    macro::TileModelUniforms u;
    u.crop[0]=raster.scaleBias.x;u.crop[1]=raster.scaleBias.y;
    u.crop[2]=raster.scaleBias.z;u.crop[3]=raster.scaleBias.w;
    u.screen[0]=float(tile.x);
    u.screen[1]=float(dev_->info().backend==gfx::Backend::Metal?tile.y:grid.height-tile.y-tile.height);
    u.screen[2]=1.f/float(rate);
    u.owner[0]=float(cmd.owner&65535u);u.owner[1]=float(cmd.owner>>16u);
    dev_->setUniforms(7,&u,sizeof u);
    const auto seed=ssrFrameSeed_;
    uploadFrameUniforms(false);ssrFrameSeed_=seed;
    bindShadowMap(0);lights.bind(2,1,2);bindTraceTextures();
    const bool ok=bindMeshDrawState(items_[cmd.sourceSlot]);
    currentPipe_={};lastItem_=nullptr;
    return ok&&dev_->gpuHealthy();
}

bool Renderer3D::enableMacroLocalTiles(uint64_t sampleBudget,uint32_t maxJobs){
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||macroOpaqueTilePass_||checkedModelMacroPlan_.valid()||
       !maxJobs||maxJobs>macro::maxTileScratchSlots||
       !dev_->supportsCompute()||!dev_->supportsRenderTargetPasses()||
       !dev_->supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D))return false;
    const auto backend=dev_->info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    macroLocalTilesRequested_=setMacroOpaqueTilePass(sampleBudget,maxJobs,[this](gfx::Device&,const MacroOpaqueTileContext& ctx){
        runMacroLocalTiles(ctx);
    },macro::ScreenTileOrder::CentreFirst,gfx::PixelFormat::RGBA32F);
    return macroLocalTilesRequested_;
}

void Renderer3D::runMacroLocalTiles(const MacroOpaqueTileContext& ctx){
    macroLocalTileStats_.planned=uint32_t(ctx.plan.tiles.size());
    macroLocalTileStats_.retainedTiles=ctx.plan.retainedTiles;
    macroLocalTileStats_.deferredPromotions=ctx.plan.deferredPromotions;
    uint64_t drawCost=0;
    if(!dev_||ctx.viewEpoch!=macroTileActiveViewEpoch_||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||rtReflectionsFrame_||
       !macro::selectedOpaqueReplayCost(*dev_,ctx.selectedCommands,drawCost)||
       !std::all_of(ctx.selectedCommands.begin(),ctx.selectedCommands.end(),
                    [this](const auto& c){
                        if(c.kind==macro::SelectedOpaqueKind::CustomOpaque)return canBindMacroTileCustom(c);
                        return c.kind==macro::SelectedOpaqueKind::Mesh?
                            canBindMacroTileMesh(c):canBindMacroTileModel(c);
                    })){
        macroLocalTileStats_.unsupportedScene=true;return;
    }
    if(std::any_of(ctx.selectedCommands.begin(),ctx.selectedCommands.end(),
          [](const auto& c){return c.kind==macro::SelectedOpaqueKind::Mesh;})&&
       !initMacroTileMeshPipelines()){
        macroLocalTileStats_.unsupportedScene=true;return;
    }
    // Each graph-pinned inventory member consumes its own ray work in
    // native-centre and candidate. GPU sources contribute their certified
    // aggregate/fixed index bound, never guessed geometry. The base phase
    // is ordinary. Compute once, before allocating scratch for any tile.
    uint64_t graphIndices=0;uint32_t graphMembers=0;
    for(const auto& command:ctx.selectedCommands)if(command.surfaceRay){
        const uint32_t count=command.surfaceRayIndexBound?command.surfaceRayIndexBound:command.cpu.indexCount;
        if(!count||count%3u||graphIndices>UINT64_MAX-count||graphMembers==UINT32_MAX){
            macroLocalTileStats_.unsupportedScene=true;return;
        }
        graphIndices+=count;++graphMembers;
    }
    uint64_t sites=0,nativePixels=0;
    for(const auto& t:ctx.plan.tiles){sites+=2*t.sampleCount()+t.pixelCount();nativePixels+=t.pixelCount();}
    macro::TileReplayBudget raster{sites,3u*macroLocalTileStats_.planned};
    macro::GpuScreenBudget compute{sites+nativePixels,4u*macroLocalTileStats_.planned};
    macro::SelectedOpaqueReplayBudget draws{macro::maxSelectedOpaqueReplayDraws,true};
    bool scratchInitialized=false;
    for(const auto& tile:ctx.plan.tiles){
        if(drawCost>draws.remainingDraws/3u||!dev_->gpuHealthy())break;
        if(!macroSurfaceRayBudget_.admitReplay(tile.pixelCount(),tile.sampleCount(),graphIndices,graphMembers)){
            ++macroLocalTileStats_.surfaceRayBudgetSkipped;continue;
        }
        if(!scratchInitialized){
            if(!macroTileScratch_.init(*dev_,gpuDeviceLease_)){
                macroLocalTileStats_.scratchUnavailable=macroLocalTileStats_.planned-macroLocalTileStats_.surfaceRayBudgetSkipped;
                return;
            }
            scratchInitialized=true;
        }
        macro::ScreenGrid grid;
        if(!macro::makeTileScreenGrid(ctx.plan.width,ctx.plan.height,tile.samplesPerAxis,
                                     ctx.clipDepthZeroToOne,grid)){++macroLocalTileStats_.failed;break;}
        const auto* scratch=macroTileScratch_.acquire(*dev_,grid,tile,&macroLocalTileStats_.scratch);
        if(!scratch){++macroLocalTileStats_.scratchUnavailable;continue;}
        const macro::TileCaptureKey key{ctx.fence,ctx.viewEpoch,grid.width,grid.height,tile.id,tile.samplesPerAxis};
        const bool ok=macro::replaySelectedMacroTile(*dev_,macroTileScratch_.evaluator(),grid,tile,key,
            ctx.sceneColor,ctx.sceneDepth,*scratch,ctx.sceneClear,raster,compute,draws,ctx.selectedCommands,
            [this](gfx::Device&,const macro::TileReplayContext& pass,const macro::SelectedOpaqueCommand& command){
                return command.kind==macro::SelectedOpaqueKind::Mesh?
                    bindMacroTileMesh(pass,command):bindMacroTileModel(pass,command);
            },macro::defaultTileFeatherPixels);
        if(!ok){++macroLocalTileStats_.failed;break;}
        ++macroLocalTileStats_.encoded;
        macroLocalTileStats_.encodedSamples+=tile.sampleCount();
        macroLocalTileStats_.encodedPixels+=tile.pixelCount();
        if(ctx.schedulingHistory)ctx.schedulingHistory->encoded(tile);
    }
    macroLocalTileStats_.drawAttempts=macro::maxSelectedOpaqueReplayDraws-draws.remainingDraws;
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
void Renderer3D::captureMarkupOpaque(const gfx::PassDesc& mainPass,int w,int h) {
    const auto request=std::exchange(markupOpaqueRequest_,{});
    if(!dev_||!targetRetirement_||!request.epoch||!request.world||
       request.width!=w||request.height!=h||w<=0||h<=0||
       std::size_t(w)*h>markup::OpaqueMetadataReadback::MaxCapturePixels||
       !macroSelectedCommands_.complete())return;
    const auto serial=dev_->frameSerial();
    if(!serial||!dev_->gpuSubmissionFence())return;
    const auto commands=macroSelectedCommands_.commands();
    uint64_t cost=0;
    if(!macro::selectedOpaqueReplayCost(*dev_,commands,cost)||cost>8192)return;
    std::vector<markup::PixelOwner> owners;
    std::vector<std::uint32_t> draws;
    std::map<std::uint64_t,std::uint32_t> tokens;
    const auto identity=[&](const auto& item)->std::optional<std::uint64_t>{
        if(request.domain==markup::PixelOwnerDomain::AuthoredScene) {
            if(item.markupAuthoredToken&&*item.markupAuthoredToken)return std::uint64_t(*item.markupAuthoredToken);
            return {};
        }
        return item.markupEntity;
    };
    bool meshes=false;
    for(const auto& command:commands) {
        if(command.kind==macro::SelectedOpaqueKind::Mesh) {
            if(!canBindMacroTileMesh(command))return;
            meshes=true;continue;
        }
        // Every opaque occluder must have a certified binder. Do not
        // publish hidden model owners when a custom/deformed draw is absent.
        if(command.macroMode>=2||command.surfaceRay||!canBindMacroTileModel(command))return;
        const auto& item=modelItems_[command.sourceSlot];
        const auto id=identity(item);
        if(!id)continue;
        if(std::uint32_t(*id)==UINT32_MAX)return;
        if(auto t=tokens.find(*id);t!=tokens.end()){++draws[t->second-1];continue;}
        if(owners.size()>=markup::PixelOwnership::MaxOwners)return;
        owners.push_back({request.world,*id});draws.push_back(1);
        tokens.emplace(*id,std::uint32_t(owners.size()));
    }
    if(owners.empty())return;
    gfx::TextureInfo depth{};
    if(!dev_->textureInfo(mainPass.depthTarget,depth)||depth.width!=w||depth.height!=h||
       depth.format!=gfx::PixelFormat::Depth||depth.sampleCount!=1||!depth.depthReplay)return;

    // Pause the already encoded opaque pass only, then resume its actual
    // colour/depth targets without clearing. The optional pass has its own
    // depth and metadata; it never composites into gameplay.
    dev_->endPass();
    struct Resume {
        Renderer3D& r;gfx::PassDesc pass;int w,h;
        ~Resume(){
            r.currentPipe_={};r.lastItem_=nullptr;
            pass.clearColorEnabled=false;pass.clearDepthEnabled=false;
            r.dev_->beginPass(pass);r.dev_->setViewport({0,0,w,h});
        }
    } resume{*this,mainPass,w,h};
    if(meshes&&!initMacroTileMeshPipelines())return;
    gfx::TextureDesc desc;
    desc.width=w;desc.height=h;desc.format=gfx::PixelFormat::RGBA32F;
    desc.filter=gfx::Filter::Nearest;desc.renderTarget=true;desc.label="MARKUP opaque metadata";
    auto meta=dev_->createTexture(desc);
    desc.format=gfx::PixelFormat::Depth;desc.label="MARKUP opaque replay depth";
    auto replayDepth=dev_->createTexture(desc);
    struct Retire {
        Renderer3D& r;gfx::TextureHandle meta,depth;
        ~Retire(){r.retireRenderTargets(meta,depth);}
    } retire{*this,meta,replayDepth};
    if(!meta.valid()||!replayDepth.valid())return;
    gfx::RenderTargetPassDesc pass;
    pass.colorCount=1;pass.colors[0].texture=meta;
    pass.colors[0].clearColor[0]=1.f;pass.colors[0].clearColor[1]=65535.f;
    pass.colors[0].clearColor[2]=65535.f;pass.colors[0].clearColor[3]=1.f;
    pass.depth.texture=replayDepth;pass.clearDepth=1.f;
    if(!dev_->beginRenderTargets(pass))return;
    bool encoded=false;
    {
        struct End {gfx::Device& d;~End(){d.endPass();}} end{*dev_};
        dev_->setViewport({0,0,w,h});
        macro::SelectedOpaqueReplayBudget budget{8192,true};
        encoded=macro::replaySelectedOpaqueCommands(*dev_,commands,budget,
            [&](gfx::Device&,const macro::SelectedOpaqueCommand& command) {
                if(command.kind==macro::SelectedOpaqueKind::Mesh) {
                    if(!macroTileMeshPipes_[0].valid()||!dev_->setPipelineChecked(macroTileMeshPipes_[0]))return false;
                    macro::TileModelUniforms u;
                    u.crop[0]=u.crop[1]=1.f;u.screen[2]=1.f;
                    u.owner[0]=u.owner[1]=65535.f; // no certified ECS owner
                    dev_->setUniforms(7,&u,sizeof u);
                    const auto seed=ssrFrameSeed_;uploadFrameUniforms(false);ssrFrameSeed_=seed;
                    bindShadowMap(0);lights.bind(2,1,2);bindTraceTextures();
                    const bool ok=bindMeshDrawState(items_[command.sourceSlot]);
                    currentPipe_={};lastItem_=nullptr;return ok&&dev_->gpuHealthy();
                }
                const auto& item=modelItems_[command.sourceSlot];
                const auto id=identity(item);
                const auto token=id?tokens.find(*id):tokens.end();
                return bindMarkupOpaqueModel(command,token==tokens.end()?UINT32_MAX:token->second);
            });
    }
    if(encoded)markupOpaqueResult_=markup::OpaqueMetadataReadback::schedule(*dev_,
        {request.epoch,serial,std::uint32_t(w),std::uint32_t(h)},std::move(owners),meta,mainPass.depthTarget,
        std::move(draws),request.domain);
}
#endif

void Renderer3D::render(const gfx::PassDesc& screenPass, PostProcess* post) {
    // The primary roster is sealed against later auxiliary-pass submissions.
    closeSunVsmColour();
    sunVsmCasterCollecting_=false;
    automaticAoCaptureAllowed_=false;
    renderSections_.clear(); sectionName_ = nullptr;
    nereidCaptureControlStats_={};
    if(dev_)checkGpuDevice(*dev_);
    drawCalls_ = 0;
    macroSlabCaptureReady_=false;macroSlabDraws_=0;
    // Explicit experiment only; the default rendering route is unchanged.
    if(!checkedModelMacroPlan_.valid()&&!macroOpaqueTilePass_&&post&&post->active())
        if(const char* enabled=std::getenv("AIVERSE_MACRO_LOCAL_TILES");enabled&&std::strcmp(enabled,"1")==0)
            enableMacroLocalTiles();
    // Synchronize persistent scene staging before any rendering passes.
    // Model shader bindings and GPU culling remain on the legacy path.
    section("scene.prepare");
    if(sunVsmFeedbackEpoch_ && !sunVsmBorrowRequested_&&!sunVsmAudienceChanged_&&sunVsmAudience_.unrestricted()&&
       sunVsmAudience_.layers==visibilityMask_&&geometryMainView_ && (hasShadowBounds_||sunVsmSourceBounds_.set) &&
       quality_==ShadowQuality::High && post && post->active() &&
       dev_->supportsPersistentDepthAtlas()) {
        if(!sunVsmReceiverFeedback_) {
            sunVsmReceiverFeedback_=std::make_shared<SunShadowReceiverFeedback>();
            sunVsmReceiverFeedback_->initialize(*dev_);
        }
        const auto source=sunVsmSourceBounds_.set?sunVsmSourceBounds_:shadowBoundsState();
        sunVsmFeedbackPrepared_=sunVsmReceiverFeedback_->prepare(lighting.sunDir,
            {source.lo,source.hi},cam_.target,sunVsmFeedbackEpoch_,sunVsmAudience_);
    }
    sunVsmSecondaryFeedbackPrepared_=false;
    if(sunVsmSecondaryFeedback_&&sunVsmSecondaryFeedbackEpoch_&&!sunVsmCasterRequested_&&
       !sunVsmFeedbackEpoch_&&geometryMainView_&&!auxiliaryModelPass_&&
       sunVsmSecondaryFeedbackAudience_.layers==visibilityMask_&&
       post&&post->active()&&dev_->gpuHealthy()){
        const auto& b=sunVsmSecondaryFeedbackBounds_;
        sunVsmSecondaryFeedbackPrepared_=sunVsmSecondaryFeedback_->prepare(lighting.sunDir,
            {b.lo,b.hi},cam_.target,sunVsmSecondaryFeedbackEpoch_,sunVsmSecondaryFeedbackAudience_);
    }
    const bool legacyGround=localVsmCasterRequested_&&!localVsmLumaSources_&&!localVsmSurfaceRequested_;
    const bool legacyVirtualDirectAllowed=!post||!post->active()||post->allowsLegacyLocalVsmDirect();
    const bool localOwnerAllowed=localVsmLumaSources_?lights.count()==0:legacyVirtualDirectAllowed;
    if(localOwnerAllowed&&localVsmFeedbackEpoch_&&geometryMainView_&&!auxiliaryModelPass_&&
       (localVsmLumaSources_||lights.quality()==LightQuality::High)&&(legacyGround||(post&&post->active()))&&
       (!localVsmSurfaceRequested_||(lights.count()<=kLocalVsmSurfaceLights&&!lights.staticPointLightsActive()))&&
       dev_->supportsPersistentDepthAtlas()){
        if(!localVsmRegistry_)localVsmRegistry_=std::make_shared<VirtualShadowLightRegistry>();
        const bool registered=localVsmLumaSources_?
            localVsmRegistry_->prepare(*localVsmLumaSources_,cam_.target,localVsmFeedbackEpoch_,localVsmFaceBudget_):
            localVsmRegistry_->prepare(lights.submittedLights(),cam_.target,localVsmFeedbackEpoch_,localVsmFaceBudget_);
        if(registered&&legacyGround)localVsmGroundPrepared_=true;
        else if(registered){
            if(!localVsmFeedback_){
                localVsmFeedback_=std::make_shared<LocalShadowReceiverFeedback>();
                localVsmFeedback_->initialize(*dev_);
            }
            localVsmFeedbackPrepared_=localVsmFeedback_->prepare(localVsmRegistry_->projections());
        }
    }
    syncPersistentModels();
    // GPU command generation must complete encoding before render passes.
    // Metal guarantees command order between compute and render encoders.
    prepareGpuModelDraws();
    // GPU ICB material resources are now grouped by exact VT atlas,
    // page-table and R8 alpha identity. Ineligible mixed/graph/deformed
    // materials still use the ordinary CPU renderer.
    prepareOcclusion();
    // Reflection probes: capture pending ones (own sun shadow per probe, so before the main one),
    // then choose the probes the model shaders see this frame.
    section("probes.bake");
    bakeReflectionProbes(post);
    updateActiveReflectionProbes();
    section("rt.prepare");
    // Opt-in ray tracing scene: BLAS/TLAS builds (+ debug ray query) before any render pass.
    // RT reflections of the post chain switch the scene on and receive TLAS + material tables.
    if(post&&post->active())post->prepareOpaqueAoGeometry(*this);
    const bool rtRequested = prepareRayTracedReflections(post);
    updateRayTracingScene();
    const bool rtPublished = rtRequested && publishRayTracedReflections(post);
    rtReflectionsFrame_ = rtPublished && post->wantsRayTracedReflections();
    // RT reflections replace the model's environment specular in the post composite: the forward
    // model SSR (trace tier) would add a second reflection on the same pixels, so it pauses while
    // the frame has a traced scene (water SSR keeps running).
    // ---- shadow pass
    section("shadow.sun");
    if (quality_ != ShadowQuality::Off && shadowMap_.valid()) {
        gfx::PassDesc sp;
        sp.depthTarget = shadowMap_;
        sp.clearColorEnabled = false;
        sp.clearDepthEnabled = true;
        dev_->beginPass(sp);
        dev_->setViewport({0, 0, shadowSize_, shadowSize_});
        dev_->setPipeline(shadowPipe_);
        uploadFrameUniforms(true);
        for (auto& it : items_) {
            if (it.flags & (kDrawNoCastShadow | kDrawUnlit) || it.color.w < 0.99f) continue;
            DrawUniforms u{};
            std::memcpy(u.model, it.model.m, sizeof u.model);
            dev_->setUniforms(0, &u, sizeof u);
            dev_->setVertexBuffer(it.mesh->vb);
            dev_->setIndexBuffer(it.mesh->ib);
            dev_->drawIndexed(it.mesh->indexCount);
            ++drawCalls_;
        }
        renderModels(0);
        for (auto& fn : customShadow_) fn(*dev_);
        dev_->endPass();
    }
    section("shadow.sunFar");
    renderFarSunShadow();
    if(sunVsmCasterPages_){
        section("shadow.vsmPages");
        renderSunVsmCasterPages();
    }

    if(post&&post->active())post->acceptLocalVsmShadowPacket(*this);
    section("shadow.spot");
    renderSpotShadow();   // High: the main spot light's shadow map (Renderer3DReflect.cpp)
    section("lights.map");
    // Legacy direct light owner only. Luma's maps belong to its own
    // sidecar and must not also attenuate or duplicate legacy sources.
    lights.clearLocalVsmLightMap();
    if(legacyVirtualDirectAllowed&&localVsmCasterPages_&&!localVsmLumaSources_&&!localVsmSurfaceRequested_&&geometryMainView_&&!auxiliaryModelPass_)
        lights.acceptLocalVsmLightMap(*localVsmCasterPages_);
    lights.renderMap();
    section("vt.feedback");


    // Virtual-texture feedback must run between render passes: the main
    // scene pass stays open for UI and must never be interrupted.
    // Skip when an asynchronous readback is outstanding; streaming
    // completion/pumping is owned by the application frame coordinator.
    const bool feedbackProducerConfigured =
        (feedbackMeshPipeline_.valid() && feedbackMeshBinder_) ||
        (feedbackModelPipeline_.valid() && feedbackModelBinder_) ||
        (feedbackMaskedModelPipeline_.valid() && feedbackMaskedModelBinder_) ||
        (feedbackLodModelPipeline_.valid() && feedbackLodModelBinder_) ||
        (feedbackMaskedLodModelPipeline_.valid() && feedbackMaskedLodModelBinder_) ||
        feedbackDeformedModelDraw_ || !customFeedback_.empty();
    if (feedbackScheduler_) {
        // A multi-domain coordinator owns its individual feedback passes,
        // filters model page IDs by domain, and routes readback only to the
        // matching streamer. Never submit the legacy single pass as well.
        feedbackScheduler_(*this);
    } else if (feedbackPass_ && feedbackPass_->ready() &&
               !feedbackPass_->pending() && !feedbackPass_->readyToSubmit() &&
               feedbackProducerConfigured) {
        renderVirtualTextureFeedback(*feedbackPass_,
                                     feedbackMeshPipeline_,
                                     feedbackMeshBinder_);
    }

    // ---- main pass (left open for the caller's UI; with a post hook: the hook's scene target)
    post_ = post && post->active() ? post : nullptr;
    // One recipe for both reflection paths: an authored PRISMA screenSpaceReflections effect also sets
    // the ray of the forward (water/model) SSR; otherwise setScreenReflections() applies.
    ssrFrameDistance_ = ssrDistance_; ssrFrameThickness_ = ssrThickness_; ssrFrameSteps_ = ssrSteps_;
    if (float distance = 0.f, thickness = 0.f; post_) {
        int steps = 0;
        if (post_->screenReflectionRay(distance, thickness, steps)) {
            if (std::isfinite(distance) && distance > 0.f) ssrFrameDistance_ = std::min(distance, 1000.f);
            if (std::isfinite(thickness) && thickness > 0.f) ssrFrameThickness_ = std::min(thickness, 20.f);
            if (steps > 0) ssrFrameSteps_ = std::clamp(steps, 4, 64);
        }
    }
    postOut_ = screenPass;
    const int sw = sceneW_ > 0 ? sceneW_ : dev_->framebufferWidth(), sh = sceneH_ > 0 ? sceneH_ : dev_->framebufferHeight();
    if(post_)post_->requestMacroTileComposition(bool(macroOpaqueTilePass_)&&!drawCallDebug_&&studioDebugMode_==0);
    const gfx::PassDesc mainPass = post_ ? post_->scenePass(screenPass, sw, sh) : screenPass;
    resolvedDepthSource_=post_?mainPass.depthTarget:gfx::TextureHandle{};
    hdrFrame_ = post_ && post_->linearScene();
    gfx::TextureInfo rippleTargetInfo{};
    auto rippleTargetFormat=hdrFrame_?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA8;
    if(mainPass.colorTarget.valid()&&dev_->textureInfo(mainPass.colorTarget,rippleTargetInfo))
        rippleTargetFormat=rippleTargetInfo.format;
    resolveNereidMobilePrograms(rippleTargetFormat); // deferred mobile water builds: fall back on failure
    prepareRippleAtlas(rippleTargetFormat); // before any main-view encoder opens
    nereidDualReflectionPipelineReady_=prepareNereidDualReflectionPipeline(rippleTargetFormat);
    macroTemporalTracking_=hdrFrame_&&post_->temporalColorResolve();
    // scenePass resets view-local RT data. Republish for the early opaque
    // consumer; the final lighting snapshot is still published at frame end.
    if(rtPublished && post_ && post_->opaqueIndirectDiffuseTargetBudget())
        refreshRayTracedReflectionLights(post_);
    lights.setLinearScene(hdrFrame_);
    section("reflection.water");
    lights.refreshRasterSurfaceMapIfNeeded();
    renderReflection();
    section("reflection.mirror");
    renderPlanarMirrors();   // planar mirrors (Renderer3DMirror.cpp): own pass, before the main pass
    // Exclude shadow, probe and reflection passes from the visible-colour ID range.
    debugMainDrawId_ = 0;
    const bool savedAuxiliary=auxiliaryModelPass_, savedProfiling=profiling_, savedDrawDebug=drawCallDebug_;
    auxiliaryModelPass_=true; profiling_=false; drawCallDebug_=false;
    // Optional material-receiver side pass. Only explicitly enabled post
    // processors can request it. The normal rendering path and all existing
    // PBR shaders are unchanged when the hook is absent. The second material
    // target owns its OWN depth (the main scene depth has not been drawn yet).
    receiverBoxes_.clear();
    if(post_ && hdrFrame_)post_->receiverBounds(receiverBoxes_);
    if(post_ && hdrFrame_ && post_->wantsMaterialReceiverPass()) {
        section("luma.materialReceiver");
        auto receiver=post_->materialReceiverPass(sw,sh);
        if(receiver.colorTarget.valid() && receiver.depthTarget.valid()) {
            dev_->beginPass(receiver);
            dev_->setViewport({0,0,sw,sh});
            lumaMaterialCapture_=true;
            uploadFrameUniforms(false);
            renderModels(1);
            for(auto& fn:customMaterialReceiver_)fn(*dev_);
            lumaMaterialCapture_=false;
            dev_->endPass();
            if(!checkedReceiverFrame_.failed())post_->materialReceiverPublished(receiver.colorTarget,sw,sh);
        }
    }
    // Optional second receiver: physical world normal and roughness. Source
    // PBR material computations are identical to the primary material pass.
    // It is never requested by existing PostProcess implementations.
    if(post_ && hdrFrame_ && post_->wantsSurfaceReceiverPass()) {
        section("luma.surfaceReceiver");
        auto surface=post_->surfaceReceiverPass(sw,sh);
        if(surface.colorTarget.valid() && surface.depthTarget.valid()) {
            dev_->beginPass(surface);
            dev_->setViewport({0,0,sw,sh});
            lumaSurfaceCapture_=true;
            uploadFrameUniforms(false);
            renderModels(1);
            for(auto& fn:customSurfaceReceiver_)fn(*dev_);
            lumaSurfaceCapture_=false;
            dev_->endPass();
            if(!checkedReceiverFrame_.failed())post_->surfaceReceiverPublished(surface.colorTarget,sw,sh);
        }
    }
    receiverBoxes_.clear();
    // Exclude shadow, probe and reflection passes from the visible-colour ID range.
    debugMainDrawId_ = 0;
    auxiliaryModelPass_=savedAuxiliary; profiling_=savedProfiling; drawCallDebug_=savedDrawDebug;
    // NEREID refraction/contact foam needs opaque colour/depth at every
    // shadow tier. Trace quality controls ray marching, not water optics.
    bool capture = modelReflections() && hdrFrame_ && traceActive();
    // Borrow the existing opaque snapshot only when it represents this
    // main HDR view. No new texture owner, no feedback from the main target.
    // Forward SSR/mirrors/RT and local tile replacement can change that
    // snapshot's meaning, so the first slab route explicitly excludes them.
    const bool slabDemand=hdrFrame_&&mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearColorEnabled&&mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        !capture&&!rtReflectionsFrame_&&planarMirrors_.empty()&&!macroOpaqueTilePass_&&
        !drawCallDebug_&&studioDebugMode_==0&&geometryMainView_&&!auxiliaryModelPass_&&
        std::any_of(modelItems_.begin(),modelItems_.end(),[this](const ModelItem& it){return macroSlabCandidate(it);});
    capture|=slabDemand;
    // The full-size opaque capture is also the main scene source. Limit
    // the experiment to matching offscreen targets and water-only demand;
    // never alter SSR, MACRO or a partially loaded main pass.
    gfx::TextureInfo captureDstColor{},captureDstDepth{};
    // Capture transfer is independent of the selected shadow sampler.
    const bool captureOptimization=captureDecision_.requestProgram&&
        dev_->info().backend==gfx::Backend::GLES3&&quality_==ShadowQuality::Low&&
        !capture&&!traceActive()&&!macroOpaqueTilePass_&&!drawCallDebug_&&studioDebugMode_==0&&
        !sceneSelectionOutline_&&mainPass.clearColorEnabled&&mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        dev_->textureInfo(mainPass.colorTarget,captureDstColor)&&
        dev_->textureInfo(mainPass.depthTarget,captureDstDepth)&&
        captureDstColor.width==sw&&captureDstColor.height==sh&&
        captureDstDepth.width==sw&&captureDstDepth.height==sh&&
        captureDstColor.sampleCount==1&&captureDstDepth.sampleCount==1&&captureDstDepth.depthReplay&&
        captureDstColor.format==(hdrFrame_?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA8)&&
        captureDstDepth.format==gfx::PixelFormat::Depth;
    captureTransferStats_.eligible=captureOptimization;
    for (const auto& it : items_) {
        const bool nereidOptics=(it.flags & kDrawWaterSurface) &&
            (it.emissive>0.001f || it.color.x>0.001f || it.color.y>0.001f || it.color.z>0.001f);
        const bool legacySsr=traceActive() && it.specular>=0.85f && !(it.flags & kDrawUnlit);
        if(!(it.color.w<0.99f && (nereidOptics || legacySsr)))continue;
        if(captureOptimization&&!captureDemandDisabled_&&nereidOptics&&!legacySsr&&
           !nereidCaptureRangeDemand(nereidRangeCullingEnabled_,nereidCaptureOnlyDiagnostic_,
               it.waterBounds.valid,nereidRangeVisible(it.waterBounds,it.model,viewProj_,clipDepthZeroToOne()))){
            ++captureTransferStats_.rejectedDemandRanges;continue;
        }
        capture=true;break;
    }
    // Custom draws that refract the opaque scene (requestOpaqueCapture): main view only.
    if(customCaptureDemand_&&geometryMainView_&&!auxiliaryModelPass_&&!probeBakePass_)capture=true;
    customCaptureTaken_=false;
    section("main.opaque");
    // Record only the actual main opaque encoder, not preparation or
    // auxiliary cameras. Opaque extension draws need their own exact replay
    // contract; until then an incomplete source inventory cannot composite.
    const bool tileInventory=macroOpaqueTilePass_&&post_&&hdrFrame_&&mainPass.colorTarget.valid()&&
       post_->macroTileCompositionTarget()==mainPass.colorTarget;
    // First bounded moving-depth route: the whole depth attachment is
    // freshly cleared and can only be owned by one stable rigid node.
    // No guessed screen bounds, mixed scene depth, GPU frontier or replay.
    const bool rigidInventory=macroTemporalTracking_&&!macroOpaqueTilePass_&&!capture&&
        !gpuModelCommandsReady_&&
        !drawCallDebug_&&studioDebugMode_==0&&!sceneSelectionOutline_&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        items_.empty()&&customOpaque_.empty()&&custom_.empty()&&
        tris_.empty()&&lines_.empty()&&planarMirrors_.empty()&&
        !modelItems_.empty()&&modelItems_.size()<=macro::maxRigidTemporalMembers&&
        std::all_of(modelItems_.begin(),modelItems_.end(),[&](const ModelItem& item){
            const auto& first=modelItems_.front();
            return first.motionPersistentId!=0&&first.motionNodeIndex>=0&&
                item.motionPersistentId==first.motionPersistentId&&
                item.motionNodeIndex==first.motionNodeIndex&&item.model==first.model&&
                item.inView&&item.rigid&&!item.gpuIndexed.valid()&&
                item.model&&!item.model->hasPortableImageAlias()&&item.outline.w==0.f&&
                item.mat&&item.mat->alpha==AlphaMode::Opaque&&!item.mat->transparent&&
                item.tint.w>=.99f&&!(item.flags&kDrawTransparent)&&
                macro::sameTemporalTransform(item.world,first.world)&&
                macro::rigidTemporalTransform(item.world);
        });
    const bool receiverInventory=macroTemporalTracking_&&post_->wantsMacroReceiverReplay()&&
        !macroOpaqueTilePass_&&!capture&&!drawCallDebug_&&studioDebugMode_==0&&!sceneSelectionOutline_&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        items_.empty()&&customOpaque_.empty()&&custom_.empty()&&
        tris_.empty()&&lines_.empty()&&planarMirrors_.empty()&&
        macro::temporalReceiverBudget(sw,sh,modelItems_.size());
    bool markupInventory=false;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    // Refuse when arming the shared receipt could change native HiZ/LOD
    // selection or interfere with another opaque replay consumer.
    markupInventory=markupOpaqueRequest_.epoch&&markupOpaqueRequest_.world&&
        markupOpaqueRequest_.width==sw&&markupOpaqueRequest_.height==sh&&
        sw>0&&sh>0&&std::size_t(sw)*sh<=markup::OpaqueMetadataReadback::MaxCapturePixels&&
        hdrFrame_&&mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        !tileInventory&&!rigidInventory&&!receiverInventory&&!macroOpaqueTilePass_&&
        !macroTemporalTracking_&&!macroSurfaceRayEnabled_&&!capture&&
        !drawCallDebug_&&studioDebugMode_==0&&
        // Scene's separate selection mask is composited after opaque replay.
        // Authored evidence covers only main opaque depth, never that overlay.
        (!sceneSelectionOutline_||markupOpaqueRequest_.domain==markup::PixelOwnerDomain::AuthoredScene)&&
        !dynamicGiAtlas_.valid()&&!modelEnvironment_.valid()&&!rtReflectionsFrame_&&
        (!gpuModelCommandsReady_||(!gpuHiZEnabled_||!GpuDrawPolicy::current().hiZ))&&
        (!gpuModelCommandsReady_||std::none_of(modelItems_.begin(),modelItems_.end(),
            [](const ModelItem& item){return item.gpuLodFadeWidth>0;}))&&
        (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan);
#endif
    if(tileInventory||rigidInventory||receiverInventory||markupInventory){
        macroSelectedCommands_.begin((tileInventory||markupInventory)?macro::maxSelectedOpaqueCommands:
            std::max(macro::maxRigidTemporalMembers,macro::maxTemporalReceiverSources));
        for(const auto& item:customOpaque_)if(!item.selected||!item.bind) {
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::CustomOpaque);break;
        }
    }
    // Partition GPU-generated commands only on the ordinary offscreen
    // opaque view. Other consumers retain the original immutable commands.
    gpuHiZReplay_.clear();gpuHiZEarly_={};gpuHiZRetests_=0;
    const auto hiZAttachments=[&] {
        gfx::TextureInfo color{},depth{};
        return dev_->textureInfo(mainPass.colorTarget,color) && dev_->textureInfo(mainPass.depthTarget,depth) &&
            color.sampleCount==1 && depth.sampleCount==1 && depth.depthReplay && depth.format==gfx::PixelFormat::Depth &&
            color.width==sw && color.height==sh && depth.width==sw && depth.height==sh;
    };
    const auto hiZInstances=[&]() -> std::span<const float> {
        if(dev_->info().backend!=gfx::Backend::Metal)return {};
        const uint32_t n=GpuTwoPassOcclusion::packable(gpuModelRecords_.size());
        if(!n)return {};
        // Skip the upload for LOD-only views and unrelated primitives.
        // Final compatibility is checked against the actual sorted order.
        constexpr auto size=GpuOcclusionSpan::batchSize;
        bool possible=false;
        for(size_t i=0;i+size<=gpuModelSlots_.size();++i){
            const auto slot=gpuModelSlots_[i];
            if(slot>=n||slot%size||gpuModelSlots_[i+size-1]!=slot+size-1)continue;
            const auto& first=modelItems_[i];
            if(!first.gpuLodAvailable && first.prim==modelItems_[i+size-1].prim &&
               (first.flags&kDrawStatic)){possible=true;break;}
        }
        if(!possible)return {};
        gpuIcbInstancesScratch_.resize(size_t(n)*36);
        for(uint32_t i=0;i<gpuModelSlots_.size();++i){
            const uint32_t slot=gpuModelSlots_[i];
            if(slot<n&&!modelItems_[i].gpuLodAvailable)
                packModelInstance(modelItems_[i],1,{1,1,1,1},gpuIcbInstancesScratch_.data()+slot*36);
        }
        return gpuIcbInstancesScratch_;
    };
    const bool hiZPrepared=gpuHiZEnabled_&&GpuDrawPolicy::current().hiZ&&gpuModelCommandsReady_&&
        gpuEncodedBatches_.empty()&&!gpuAdaptiveInstancingFallback_&&
        geometryMainView_&&!auxiliaryModelPass_&&
        !capture&&!drawCallDebug_&&!studioDebugMode_&&!sceneSelectionOutline_&&
        !macroSelectedCommands_.active()&&!macroOpaqueTilePass_&&!macroSurfaceRayEnabled_&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&sw>0&&sh>0&&hiZAttachments()&&
        gpuHiZ_.begin(*dev_,gpuModelCommands_,gpuModelSubmission_,gpuModelRecords_.size(),
                      viewProj_,uint32_t(sw),uint32_t(sh),hiZInstances());
    auto* orderedLod=hiZPrepared ? gpuModelCommands_.lodRuns(gpuModelFrame_,gpuModelSubmission_) : nullptr;
    const auto lodSource=hiZPrepared ? gpuHiZ_.early() : gfx::BufferHandle{};
    if(orderedLod && lodSource.valid())prepareOrderedLod(*orderedLod,lodSource,lodSource,false);
    if(capture) {
        cpuSection("main.captureBegin");
        capture=beginSceneCapture(sw,sh);
        customCaptureTaken_=capture&&customCaptureDemand_&&sceneColor_.valid();
    }
    cpuSection("main.opaqueMeshes");
    if(capture)macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::SceneCapture);
    // Optional source construction outside the colour encoder; actual
    // native pipeline selection is checked in the encoder below.
    gfx::PipelineHandle virtualLit{};
    if(!capture&&sunVsmColourRequested_&&prepareSunVsmColour(mainPass,sw,sh))
        virtualLit=sunVsmLitPipeline();
    // The original light map remains bound for every unsupported receiver.
    // The alternate shader evaluates ALL submitted lights, not a second
    // contribution added to the already accumulated map.
    LocalVsmSurfacePacket surfaceLights;
    gfx::PipelineHandle surfaceLit{};
    if(!capture&&legacyVirtualDirectAllowed&&localVsmSurfaceRequested_&&!localVsmLumaSources_&&localVsmCasterPages_&&post_&&post_->active()&&
       geometryMainView_&&!auxiliaryModelPass_&&!probeBakePass_&&!hwShadowCompare_&&
       !drawCallDebug_&&!studioDebugMode_&&!sceneSelectionOutline_&&!rippleAtlasBinding_&&
       !surfaceGBufferRequested_&&!post_->wantsSurfaceGBuffer()&&!post_->wantsSpecularGBuffer()&&
       !post_->wantsMaterialReceiverPass()&&!post_->wantsSurfaceReceiverPass()&&
       !post_->temporalShadowResolve()&&!post_->temporalColorResolve()&&
       !macroSurfaceRayEnabled_&&!macroSelectedCommands_.active()&&!macroOpaqueTilePass_&&
       !rtReflectionsFrame_&&mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()){
        gfx::TextureInfo colour{},depth{};
        if(dev_->textureInfo(mainPass.colorTarget,colour)&&dev_->textureInfo(mainPass.depthTarget,depth)&&
           colour.sampleCount==1&&depth.sampleCount==1&&depth.format==gfx::PixelFormat::Depth&&
           colour.width==sw&&colour.height==sh&&depth.width==sw&&depth.height==sh&&
           (colour.format==gfx::PixelFormat::RGBA8||colour.format==gfx::PixelFormat::RGBA16F)&&
           lights.buildLocalVsmSurfacePacket(*localVsmCasterPages_,surfaceLights)){
            surfaceLit=sunVsmColourResourcesCurrent()?sunVsmLitPipeline(true):localVsmSurfaceLitPipeline();
            // Model admission depends on the packet, not on mesh shader success.
            if(surfaceLights.valid()){
                localVsmSurfaceStats_.admitted=true;
                localVsmSurfaceStats_.bindingFence=surfaceLights.fence;
                localVsmSurfaceStats_.lights=size_t(surfaceLights.uniforms.info.x);
                localVsmSurfaceStats_.mapLights=size_t(surfaceLights.uniforms.info.y);
            }
        }
    }
    const bool surfaceLitCombined=sunVsmColourPass_;
    if (!capture) dev_->beginPass(mainPass);
    dev_->setViewport({0, 0, sw, sh});
    for(uint32_t source=0;source<customOpaque_.size();++source) {
        auto& item=customOpaque_[source];
        if(!item.selected){if(item.ordinary)item.ordinary(*dev_);continue;}
        CustomOpaqueRecord record;
        if(macroSelectedCommands_.active()) {
            record=[this,source](macro::SelectedOpaqueCommand c){
                c.kind=macro::SelectedOpaqueKind::CustomOpaque;
                c.sourceSlot=source;c.owner=macro::selectedCustomOpaqueOwner(source);
                return macroSelectedCommands_.append(c);
            };
        }
        // A failed selected draw invalidates only the optional replay;
        // it must not be interpreted as a complete opaque inventory.
        if(!item.selected(*dev_,record)||!dev_->gpuHealthy())
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
    }
    dev_->setPipeline(litPipe_);
    uploadFrameUniforms(false);
    bindShadowMap(0);
    lights.bind(2, 1, 2);
    bindTraceTextures();
    gfx::PipelineHandle opaqueMeshPipe=litPipe_;
    auto drawItem = [&](const DrawItem& it,uint32_t mergedIndexCount=0) {
        bool virtualReceiver=false,surfaceReceiver=false;
        // Untagged glossy puddles can also select the water branch in the
        // ordinary lit shader. Keep them on that established path.
        const bool combinedSurface=sunVsmColourPass_;
        if(surfaceLit.valid()&&combinedSurface==surfaceLitCombined&&it.color.w>=.99f&&it.specular<.85f&&
           !(it.flags&(kDrawWaterSurface|kDrawNereidCascade|kDrawUnlit|kDrawNoReceiveShadow))&&
           surfaceLights.fence==dev_->gpuSubmissionFence()){
            if(dev_->setPipelineChecked(surfaceLit)&&(!combinedSurface||bindSunVsmReceiverTextures())){
                dev_->setUniforms(3,&surfaceLights.uniforms,sizeof(surfaceLights.uniforms));
                dev_->setTexture(localVsmSurfaceAtlasSlot(combinedSurface),surfaceLights.atlas);
                dev_->setTexture(localVsmSurfaceTableSlot(combinedSurface),surfaceLights.table);
                dev_->setTexture(localVsmSurfaceSpotSlot(combinedSurface),surfaceLights.spot);
                opaqueMeshPipe=surfaceLit;surfaceReceiver=true;virtualReceiver=combinedSurface;
            }else ++localVsmSurfaceStats_.pipelineFallbacks;
        }
        if(surfaceLit.valid()&&!surfaceReceiver){
            dev_->setPipeline(litPipe_);opaqueMeshPipe=litPipe_;
        }
        // The transparent path later owns its own blend pipeline. Never
        // change it here, and keep water/no-receive/unlit on the legacy PSO.
        if(!surfaceReceiver&&sunVsmColourPass_&&it.color.w>=.99f){
            const bool wants=!(it.flags&(kDrawWaterSurface|kDrawNereidCascade|kDrawUnlit|kDrawNoReceiveShadow));
            if(wants&&virtualLit.valid()&&sunVsmColourResourcesCurrent()){
                if(opaqueMeshPipe==virtualLit||dev_->setPipelineChecked(virtualLit)){
                    virtualReceiver=bindSunVsmReceiverTextures();
                    if(virtualReceiver)opaqueMeshPipe=virtualLit;
                }
            }
            if(!virtualReceiver){
                if(wants)++sunVsmLightingStats_.pipelineFallbacks;
                // A failed checked bind may have changed native state even
                // though it returned false; always restore the ordinary PSO.
                dev_->setPipeline(litPipe_);opaqueMeshPipe=litPipe_;
            }
        }
        if(!bindMeshDrawState(it))return;
        dev_->setVertexBuffer(it.mesh->vb);
        dev_->setIndexBuffer(it.mesh->ib);
        const uint32_t drawCount=mergedIndexCount?mergedIndexCount:
            (it.waterIndexCount?it.waterIndexCount:it.mesh->indexCount);
        if(surfaceReceiver){
            if(dev_->drawIndexedChecked(drawCount,it.waterFirstIndex,0,1,true)){
                ++localVsmSurfaceStats_.meshDraws;
                if(virtualReceiver)++localVsmSurfaceStats_.combinedMeshDraws;
            }else{
                if(!dev_->gpuHealthy())return;
                ++localVsmSurfaceStats_.pipelineFallbacks;
                if(virtualReceiver)++sunVsmLightingStats_.pipelineFallbacks;
                surfaceReceiver=false;virtualReceiver=false;opaqueMeshPipe=litPipe_;
                if(!dev_->setPipelineChecked(litPipe_))return;
                dev_->drawIndexed(drawCount,it.waterFirstIndex);
            }
        }else if(virtualReceiver){
            if(!dev_->drawIndexedChecked(drawCount,it.waterFirstIndex,0,1,true)){
                // Native checked draw refuses before encoding on a healthy
                // device. Do not retry after device loss.
                if(!dev_->gpuHealthy())return;
                ++sunVsmLightingStats_.pipelineFallbacks;
                virtualReceiver=false;opaqueMeshPipe=litPipe_;
                if(!dev_->setPipelineChecked(litPipe_))return;
                dev_->drawIndexed(drawCount,it.waterFirstIndex);
            }
        }else dev_->drawIndexed(drawCount,it.waterFirstIndex);
        if(sunVsmColourPass_&&it.color.w>=.99f){
            if(virtualReceiver)++sunVsmLightingStats_.meshDraws;
            else ++sunVsmLightingStats_.conventionalMeshDraws;
        }
        if(macroSelectedCommands_.active()&&it.color.w>=.99f){
            macro::SelectedOpaqueCommand cmd;
            cmd.kind=macro::SelectedOpaqueKind::Mesh;
            cmd.sourceSlot=uint32_t(&it-items_.data());
            cmd.owner=macro::selectedOpaqueOwner(true,cmd.sourceSlot);
            cmd.pipeline=litPipe_;cmd.vertex=it.mesh->vb;cmd.index=it.mesh->ib;
            cmd.cpu={drawCount,1,it.waterFirstIndex,0,0};
            macroSelectedCommands_.append(cmd);
        }
        ++drawCalls_;
        // drawItem is only used by the current camera's colour pass.
        profile_.cameraMeshTriangles += uint64_t(drawCount) / 3;
    };
    for (auto& it : items_) if (it.color.w >= 0.99f) drawItem(it);
    if(opaqueMeshPipe!=litPipe_)dev_->setPipeline(litPipe_);
    // The per-phase profile also includes reflection/SSR replay. Snapshot
    // only the *first* main-camera opaque pass so a triangle is not counted
    // twice when the same visible surface is drawn for another target.
    const uint32_t opaqueStart = profile_.triangles[1];
    // Shared surface G-buffer (SurfaceGBuffer.h): only on request, the opaque models move into an
    // MRT pass over the same colour/depth (loaded), then the open pass resumes without clears.
    const gfx::TextureHandle opaqueColor = capture ? sceneColor_ : mainPass.colorTarget;
    const gfx::TextureHandle opaqueDepth = capture ? sceneDepth_ : mainPass.depthTarget;
    // With the forward model SSR the opaque models are drawn twice (capture, then shaded with SSR into the
    // main target): the G-buffer belongs to the second, final pass - the one PRISMA reads. Written into the
    // capture target instead, Metal showed an upside-down copy of the room over the frame (museum hall 6).
    const bool forwardSsrShade = capture && modelReflections() && hdrFrame_ && traceActive();
    section("main.gbufferModels");
    const bool gbufferPass = !forwardSsrShade && beginSurfaceGBufferPass(opaqueColor, opaqueDepth, sw, sh);
    if(gbufferPass||surfaceGBufferStatus_.requested)closeSunVsmColour();
    if(gbufferPass)macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::SurfaceMrt);
    // First temporal graph route: canonical post owner, CPU-selected
    // rigid graphs only. Native MRT has no direct graph receipt yet;
    // preserve the ordinary colour draw and use exact metadata replay.
    const bool graphTemporalView=macroTemporalTracking_&&macroSurfaceRayEnabled_&&macroSurfaceRayTemporal_&&
        post_->acceptsMacroSurfaceRayTemporal()&&!post_->temporalShadowResolve()&&
        !gpuModelCommandsReady_&&!macroOpaqueTilePass_&&
        std::any_of(modelItems_.begin(),modelItems_.end(),[&](const ModelItem& it){
            return it.inView&&it.model&&it.mat&&it.mat->macroSurfaceRay&&!it.gpuIndexed.valid()&&
                (!it.model->hasPortableImageAlias()||(receiverInventory&&macroPortableReceiverCandidate(it)));
        });
    const char* receiverMrt=std::getenv("AIVERSE_MACRO_TEMPORAL_MRT");
    if(receiverMrt&&std::strcmp(receiverMrt,"1")==0&&receiverInventory&&!rigidInventory&&!graphTemporalView&&
       !gbufferPass&&!surfaceGBufferStatus_.requested&&mainPass.clearColorEnabled)
        macroReceiverMrtPass_=&mainPass;
    // First direct graph route: ordinary single-sample HDR colour/depth.
    // The opt-in canonical temporal route is current-only on graph
    // pixels. Other temporal, capture and G-buffer paths stay baked.
    macroSurfaceRayMainPass_=false;
    if(macroSurfaceRayEnabled_&&hdrFrame_&&!capture&&!gbufferPass&&(!macroTemporalTracking_||graphTemporalView)&&
       !macroReceiverMrtPass_&&!surfaceGBufferStatus_.requested&&!sceneSelectionOutline_&&
       !post_->wantsMaterialReceiverPass()&&!post_->wantsSurfaceReceiverPass()&&sw>0&&sh>0&&
       mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
       (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan)){
        gfx::TextureInfo c{},d{};
        macroSurfaceRayMainPass_=dev_->textureInfo(mainPass.colorTarget,c)&&dev_->textureInfo(mainPass.depthTarget,d)&&
            c.width==sw&&c.height==sh&&d.width==sw&&d.height==sh&&
            c.format==gfx::PixelFormat::RGBA16F&&d.format==gfx::PixelFormat::Depth;
        // The native pipeline uses sampleCount=1. Where the RHI exposes
        // resource metadata, reject a multisampled target up front as well.
        if(macroSurfaceRayMainPass_){
            for(const auto& r:dev_->textureResources())
                if((r.handle==mainPass.colorTarget||r.handle==mainPass.depthTarget)&&r.sampleCount!=1)
                    macroSurfaceRayMainPass_=false;
        }
        macroSurfaceRayWidth_=uint32_t(sw);macroSurfaceRayHeight_=uint32_t(sh);
    }
    // Independent ray governor: consume the existing completed view
    // query before the first graph bind, whether or not tiles were enabled.
    // Disabled/incompatible views retire their CPU policy state. Never
    // reset an in-progress budget or borrow another view's timing.
    const uint64_t rayCeiling=macroSurfaceRayMainPass_?macroSurfaceRayBudget_.stats.limits.requestedSites:0;
    const auto rayLimits=post_?post_->macroSurfaceRayBudgetLimits(rayCeiling,
        macroSurfaceRayWidth_,macroSurfaceRayHeight_,macroSurfaceRayMainPass_&&macroSurfaceRayAdaptive_):
        macro::fixedSurfaceRayLimits(rayCeiling);
    macroSurfaceRayBudget_.begin(rayCeiling,rayLimits);
    const bool hiZPass=hiZPrepared&&!gbufferPass&&!surfaceGBufferStatus_.requested;
    if(hiZPass){
        gpuHiZEarly_=gpuHiZ_.early();
        if(gpuHiZEarly_.valid())gpuHiZReplay_.reserve(gpuModelRecords_.size());
    }
    {
        // Restrict the borrow to this synchronous ordinary colour pass.
        // Auxiliary capture and Hi-Z replays must not inherit it.
        struct ResetLocalSurface { const LocalVsmSurfacePacket*& packet;
            ~ResetLocalSurface(){packet=nullptr;}
        } resetLocalSurface{localVsmSurfaceModelPacket_};
        if(surfaceLights.valid()&&!gbufferPass&&
           !surfaceGBufferStatus_.requested&&!hiZPass)
            localVsmSurfaceModelPacket_=&surfaceLights;
        const char* prepassEnv=std::getenv("AIVERSE_DEPTH_PREPASS");
        const bool prepass=prepassEnv&&(prepassEnv[0]=='0'||prepassEnv[0]=='1')?prepassEnv[0]=='1':depthPrepassEnabled_;
        if(prepass&&geometryMainView_&&!auxiliaryModelPass_){
            depthPrepass_=true;renderModels(1);depthPrepass_=false;
            currentPipe_={};lastItem_=nullptr;
        }
        renderModels(1);
    }
    gpuHiZEarly_={};
    if(hiZPass){
        dev_->endPass();
        const auto deferred=gpuHiZ_.finish(*dev_,opaqueDepth);
        if(orderedLod && orderedLod->submitted)
            prepareOrderedLod(*orderedLod,deferred,lodSource,true);
        auto resume=mainPass;resume.clearColorEnabled=false;resume.clearDepthEnabled=false;
        dev_->beginPass(resume);dev_->setViewport({0,0,sw,sh});
        uploadFrameUniforms(false);bindShadowMap(0);
        currentPipe_={};lastItem_=nullptr;
        // Re-bind only items whose early submission actually used the
        // partition. The GPU zeroes non-candidates and still-hidden draws.
        const auto original=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
        for(size_t i=0;i<gpuHiZReplay_.size();){
            const auto& span=gpuHiZReplay_[i];
            if(span.mask==GpuOcclusionSpan::orderedMask){
                ++i;
                if(drawOrderedLod(*orderedLod,span.slot,true))continue;
                // The late encoder can reject an entire run. Retry only the
                // previously partitioned slots in the exact same order.
                const auto& page=orderedLod->pages[span.slot];
                for(const auto index:std::span(orderedLod->items).subspan(page.begin,page.end-page.begin)){
                    const auto& item=modelItems_[index];
                    const GpuOcclusionSpan retry{index,gpuModelSlots_[index],item.gpuLodPart ? 1u : 3u};
                    GpuOcclusionSpan::Result sent{};
                    if(drawModelBatch(&index,1,1,false)){
                        sent=retry.submit(deferred,original,[&](auto args,size_t offset){
                            return dev_->drawIndexedGpuIndirect(args,offset);
                        });
                        gpuHiZRetests_+=GpuOcclusionSpan::count(sent.partitioned);
                        drawCalls_+=GpuOcclusionSpan::count(sent.issued);
                        profile_.draws[1]+=GpuOcclusionSpan::count(sent.issued);
                        lastItem_=&item;
                    }
                    if(sent.issued!=retry.mask){
                        currentPipe_={};lastItem_=nullptr;
                        drawModelBatch(&index,1,1);
                    }
                }
                continue;
            }
            if (modelItems_[span.item].gpuLodFadeWidth>0) {
                if (const size_t run=submitGpuLodRun({},std::span(gpuHiZReplay_).subspan(i),deferred,original)) {
                    i+=run;
                    continue;
                }
            }
            ++i;
            if(span.mask==GpuOcclusionSpan::batchMask){
                uint32_t items[GpuOcclusionSpan::batchSize];
                for(uint32_t k=0;k<GpuOcclusionSpan::batchSize;++k)items[k]=span.item+k;
                if(drawModelBatch(items,GpuOcclusionSpan::batchSize,1,false,true) &&
                   gpuHiZ_.drawPacked(*dev_,deferred,span.slot)){
                    gpuHiZRetests_+=GpuOcclusionSpan::batchSize;
                    ++drawCalls_;++profile_.draws[1];
                    lastItem_=&modelItems_[span.item];
                }else{
                    currentPipe_={};lastItem_=nullptr;
                    for(const auto item:items)drawModelBatch(&item,1,1);
                }
                continue;
            }
            GpuOcclusionSpan::Result result{};
            if (drawModelBatch(&span.item,1,1,false)) {
                result=span.submit(deferred,original,[&](auto args,size_t offset) {
                    return dev_->drawIndexedGpuIndirect(args,offset);
                });
                gpuHiZRetests_+=GpuOcclusionSpan::count(result.partitioned);
                drawCalls_+=GpuOcclusionSpan::count(result.issued);
                profile_.draws[1]+=GpuOcclusionSpan::count(result.issued);
                lastItem_=&modelItems_[span.item];
            }
            if(result.issued!=span.mask){
                // Even the unpartitioned indirect route failed. An opaque
                // CPU fallback cannot introduce holes or alpha overdraw.
                currentPipe_={};lastItem_=nullptr;
                drawModelBatch(&span.item,1,1);
            }
        }
    }
    closeSunVsmColour();
    macroSurfaceRayMainPass_=false;
    macroReceiverMrtPass_=nullptr;
    const uint32_t opaqueEnd=profile_.triangles[1];
    section("main.afterModels");
    if (gbufferPass) endSurfaceGBufferPass(opaqueColor, opaqueDepth, sw, sh);
    // This is the actual main-camera opaque pass; before this point
    // modelViewProvenance describes staging decisions only.
    modelSubmissionMainEncoded_=true;
    profile_.cameraModelTriangles += uint32_t(opaqueEnd - opaqueStart);
    if (!sceneSelectionOutline_) {
        if(macroSelectedCommands_.active()&&std::any_of(modelItems_.begin(),modelItems_.end(),
                [](const ModelItem& item){return item.inView&&item.outline.w>0.f;}))
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::Outline);
        renderModels(3); // legacy game outline; editor uses a depth-tested mask
    }
    if (capture) {
        section("main.captureReplay");
        endSceneCapture(mainPass, sw, sh,captureOptimization&&!captureTransferDisabled_); dev_->setViewport({0, 0, sw, sh});
        // CPU attribution only: the GPU encoder opened by the replay can
        // also contain later draws, so its timeline is not a copy-only timer.
        cpuSection("main.captureRestore");
        macroSlabCaptureReady_=slabDemand&&ssrThisFrame_&&dev_->gpuHealthy()&&
            sceneColor_.valid()&&sceneDepth_.valid()&&sceneColor_!=mainPass.colorTarget&&sceneDepth_!=mainPass.depthTarget;
        // endSceneCapture opens a new encoder. Restore camera and lighting
        // for the transparent draws that follow the fullscreen copy.
        if (!forwardSsrShade) {
            const auto nextSeed=ssrFrameSeed_;
            ssrFrameSeed_=nextSeed-1;
            uploadFrameUniforms(false);
            ssrFrameSeed_=nextSeed;
        }
        // The blit binds scene color at slot 0; model shaders expect the sun depth map there.
        bindShadowMap(0);
        // Read the first opaque pass while shading into a different target (no feedback).
        if (forwardSsrShade) {
            cpuSection("main.captureSsrModels");
            const bool shadedGbuffer = beginSurfaceGBufferPass(mainPass.colorTarget, mainPass.depthTarget, sw, sh);
            uploadFrameUniforms(false); renderModels(1);
            if (shadedGbuffer) endSurfaceGBufferPass(mainPass.colorTarget, mainPass.depthTarget, sw, sh);
        }
    }
    cpuSection("main.opaqueFinalize");
    if(macroSelectedCommands_.active()&&mirrorReady_&&mirrorStats_.active>=0&&
       size_t(mirrorStats_.active)<planarMirrors_.size()&&mirrorPipe_.valid())
        macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::Mirror);
    drawPlanarMirrorSurface();   // opaque: before translucent meshes, so glass in front stays on top
    const bool macroCommandsComplete=macroSelectedCommands_.seal();
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(markupInventory&&macroCommandsComplete)captureMarkupOpaque(mainPass,sw,sh);
    markupOpaqueRequest_={};
#endif
    if(rigidInventory&&macroCommandsComplete&&!macroPortableReplaySeen_&&!macroTemporalStamp_.uncertain&&!macroTemporalStamp_.surfaceGraphMembers&&
       macroTemporalStamp_.count==modelItems_.size()&&
       macroTemporalStamp_.depthMembers==modelItems_.size()&&
       macroSelectedCommands_.commands().size()==modelItems_.size()){
        std::array<bool,macro::maxRigidTemporalMembers> seen{};
        bool exact=true;
        for(const auto& cmd:macroSelectedCommands_.commands()){
            if(!macro::validSelectedOpaqueCommand(cmd)||cmd.kind==macro::SelectedOpaqueKind::Mesh||
               cmd.gpuSelected()||cmd.instancePalette||cmd.macroMode<2||
               cmd.sourceSlot>=modelItems_.size()||seen[cmd.sourceSlot]||
               !modelItems_[cmd.sourceSlot].macroTemporalDepthEncoded){
                exact=false;break;
            }
            seen[cmd.sourceSlot]=true;
        }
        if(exact){
            macro::RigidTemporalFrame proof{macroTemporalIdentityStamp_,modelItems_.front().world,true};
            if(macro::validRigidTemporalFrame(proof))macroRigidMotion_=proof;
        }
    }
    // A certified exclusive rigid node already has actual-depth motion
    // without an additional raster pass or receiver history. Keep that
    // fast path even when the multi-source option is enabled.
    if(receiverInventory&&macroCommandsComplete&&macroTemporalStamp_.depthMembers&&
       !macroRigidMotion_.certified&&!macroReceiverFrame_.encoded)
        replayMacroTemporalReceivers(*post_,mainPass,sw,sh);
    // The local native replay has independently checked every draw. Even
    // if it fails or is unavailable, never permit whole-view colour/motion
    // fallback for an opted-in portable frontier (including its neighbours).
    if(macroPortableReplaySeen_){
        macroTemporalStamp_.uncertain=true;macroTemporalIdentityStamp_.uncertain=true;
    }
    // Close only the actual final opaque pass. Never touch a swapchain/LDR
    // target, a shadow/SSR capture, or the whole-view SSAA path. The post
    // owner must explicitly publish this same storage-capable scene texture.
    auto macroPass=std::move(macroOpaqueTilePass_);macroOpaqueTilePass_={};
    const uint64_t macroBudget=std::exchange(macroOpaqueTileSampleBudget_,0);
    const uint32_t macroJobs=std::exchange(macroOpaqueTileMaxJobs_,0);
    const auto macroOrder=std::exchange(macroOpaqueTileOrder_,macro::ScreenTileOrder::Scanline);
    const bool automaticMacro=std::exchange(macroLocalTilesRequested_,false);
    macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    if(macroCommandsComplete&&macroPass&&post_&&hdrFrame_&&!drawCallDebug_&&studioDebugMode_==0&&
       mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
       post_->macroTileCompositionTarget()==mainPass.colorTarget){
        macro::ScreenTilePlan plan;
        const uint64_t fence=dev_->gpuSubmissionFence();
        // The post owner supplies a separate history for each stable view.
        // Begin even for a zero-capacity plan: failed/absent work must not
        // seed the next frame. CPU serial only controls scheduling history.
        auto* history=automaticMacro?post_->macroTileHistory():nullptr;
        if(history)history->begin(dev_->frameSerial(),uint32_t(sw),uint32_t(sh));
        struct FinishMacroHistory {
            macro::ScreenTileHistory* history;
            ~FinishMacroHistory(){if(history)history->finish();}
        } finishMacroHistory{history};
        uint64_t effectiveBudget=macroBudget;
        uint32_t jobs=macroJobs;
        if(automaticMacro){
            const auto limits=history?history->replayGovernor().limits():macro::AdaptiveReplayLimits{};
            macroLocalTileStats_.adaptive=limits;
            const uint32_t stableJobs=macroTileScratch_.availableStableJobs(*dev_);
            const uint32_t submissionJobs=macroTileScratch_.availableStableJobs(*dev_,limits.submissionJobs);
            macroLocalTileStats_.submissionJobLimit=submissionJobs;
            // Record an eligible demand even when the previous camera
            // used all slots. Otherwise late views can never join rotation.
            jobs=std::min({macroJobs,limits.viewJobs,macroTileDemandCollector_.stats().uniqueTiles});
            if(macroBudget<4u||!fence||!dev_->gpuHealthy())jobs=0;
            if(jobs){
                uint64_t cost=0;
                if(dynamicGiAtlas_.valid()||modelEnvironment_.valid()||rtReflectionsFrame_||
                   !macro::selectedOpaqueReplayCost(*dev_,macroSelectedCommands_.commands(),cost)||
                   !std::all_of(macroSelectedCommands_.commands().begin(),macroSelectedCommands_.commands().end(),
                       [this](const auto& c){return c.kind==macro::SelectedOpaqueKind::Mesh?
                           canBindMacroTileMesh(c):canBindMacroTileModel(c);})){
                    macroLocalTileStats_.unsupportedScene=true;jobs=0;
                }else{
                    macroLocalTileStats_.replayDrawsPerPass=cost;
                    const uint32_t limited=macro::limitScreenTileReplayJobs(jobs,cost,macro::maxSelectedOpaqueReplayDraws);
                    macroLocalTileStats_.drawLimitedJobs=jobs-limited;jobs=limited;
                }
            }
            macroLocalTileStats_.fairness=macroReplayViewScheduler_.claim(fence,
                history?history->replayViewIdentity():0u,jobs,stableJobs,submissionJobs);
            jobs=macroLocalTileStats_.fairness.jobs;
            effectiveBudget=std::min(macroBudget,uint64_t(jobs)*macro::screenTileSide*
                macro::screenTileSide*limits.samplesPerPixel);
            macroLocalTileStats_.adaptiveSampleBudget=effectiveBudget;
            macroLocalTileStats_.replayJobLimit=jobs;
        }
        const auto preferences=history?history->preferences():std::span<const macro::ScreenTilePreference>{};
        const auto quality=automaticMacro?macro::ScreenTileQualityPolicy::CoverageFirst:
            macro::ScreenTileQualityPolicy::QualityFirst;
        const bool validPlan=fence&&dev_->gpuHealthy()&&planMacroTiles(effectiveBudget,jobs,plan,macroOrder,preferences,quality)&&
            plan.width==uint32_t(sw)&&plan.height==uint32_t(sh);
        if(automaticMacro&&validPlan){
            macroLocalTileStats_.uniqueDemands=plan.uniqueDemands;
            macroLocalTileStats_.skippedTiles=plan.skippedTiles;
            macroLocalTileStats_.downgradedTiles=plan.downgradedTiles;
            macroLocalTileStats_.plannedSamples=plan.sampleCount;
            for(const auto& tile:plan.tiles)macroLocalTileStats_.plannedPixels+=tile.pixelCount();
        }
        if(validPlan&&!plan.tiles.empty()){
            static std::atomic<uint64_t> nextMacroViewEpoch{1};
            const uint64_t epoch=nextMacroViewEpoch.fetch_add(1,std::memory_order_relaxed);
            if(epoch){
                const MacroOpaqueTileContext context{fence,epoch,mainPass.colorTarget,mainPass.depthTarget,
                    viewProj_,clipDepthZeroToOne(),plan,macroSelectedCommands_.commands(),
                    {mainPass.clearColor[0],mainPass.clearColor[1],mainPass.clearColor[2],mainPass.clearColor[3]},history};
                dev_->endPass();
                {
                    macroTileActiveViewEpoch_=epoch;
                    struct ResetMacroEpoch {
                        uint64_t& value;
                        ~ResetMacroEpoch(){value=0;}
                    } resetMacroEpoch{macroTileActiveViewEpoch_};
                    // Local HDR replay can change the sample pattern without
                    // a corresponding per-pixel identity/velocity attachment.
                    if(macroTemporalTracking_)macroTemporalStamp_.uncertain=true;
                    macroPass(*dev_,context); // producer must close its own encoders
                }
                currentPipe_={};lastItem_=nullptr;
                auto resume=mainPass;
                resume.clearColorEnabled=false;resume.clearDepthEnabled=false;
                dev_->beginPass(resume);dev_->setViewport({0,0,sw,sh});
            }
        }
    }
    // translucent meshes (water, ghosts) before overlays so that overlays (fog of war, markers) stay on top
    cpuSection("main.transparentMeshes");
    // A custom prepass may have changed the mobile route since preparation.
    // Resolve deferred packets before legacy range batching if it did.
    if(rippleSelectionTexture_.valid()&&!mobileSingleCompare()){
        materializeDeferredRipplePackets(false);retireRippleAtlas();
        rippleAtlasStats_.cpuDeferredPackets=0;
        rippleAtlasStats_.gpuSelectionFallback=true;rippleAtlasStats_.fallback=true;
        rippleAtlasStats_.scheduler.gpu=false;
        rippleAtlasStats_.scheduler.reason=RippleSchedulerReason::Unavailable;
    }
    bool any = false;
    gfx::PipelineHandle blendPipe{},boundBlendPipe{};
    const auto prepareBlend=[&] {
        if(any)return;
        rippleAtlasBinding_=rippleAtlasTexture_.valid()&&mobileSingleCompare();
        rippleAtlasStats_.active=rippleAtlasBinding_;
        const bool dual=nereidDualReflectionPipelineReady_&&lights.nereidDualReflectionReady()&&!rippleAtlasBinding_;
        blendPipe=dual?nereidDualReflectionPipe_:(rippleAtlasBinding_?rippleAtlasPipe_:
            (mobileBlendPipe_.valid() && mobileSingleCompare() ? mobileBlendPipe_ : litBlendPipe_));
        boundBlendPipe=blendPipe;
        dev_->setPipeline(blendPipe);
        uploadFrameUniforms(false); bindShadowMap(0); lights.bind(2, 1, 2); bindTraceTextures();
        if(dual)lights.bindNereidSecondaryReflection(7);
        any = true;
    };
    // Same uniform layout, texture slots and blend state: switching between the mobile and lite programs only
    // changes the GL program (UBO bindings and texture units are global state).
    const auto selectBlendPipe=[&](gfx::PipelineHandle pipe) {
        if(pipe.id==boundBlendPipe.id)return;
        dev_->setPipeline(pipe);boundBlendPipe=pipe;
    };
    const bool liteRoute=mobileLitePipe_.valid()&&mobileSingleCompare()&&!drawCallDebug_&&studioDebugMode_==0;
    const bool liteInterior=!lights.interiorVolumes().empty();
    // The refraction capture has finished. Requalify the same primary
    // directional binding for water only; never expose it during replay.
    gfx::PipelineHandle waterVsmPipe{};
    if(!forwardSsrShade&&!gbufferPass&&!macroSlabCaptureReady_&&
       !nereidDualReflectionPipelineReady_&&!rippleAtlasTexture_.valid()&&
       !mobileSingleCompare()&&sunVsmColourRequested_&&
       std::any_of(items_.begin(),items_.end(),[](const DrawItem& it){
           return (it.flags&kDrawWaterSurface)&&it.color.w<.99f&&
               !(it.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawNereidCascade));
       })&&prepareSunVsmColour(mainPass,sw,sh)){
        waterVsmPipe=sunVsmLitPipeline(false,true);
    }
    closeSunVsmColour();
    const auto encodeWater=[&](const DrawItem& item,uint32_t count,uint32_t sourceRanges) {
        prepareBlend();
        const auto before=drawCalls_;
        bool encodedVirtual=false;
        if(waterVsmPipe.valid()&&blendPipe==litBlendPipe_&&
           !(item.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawNereidCascade))){
            // U1 is extended only for this draw. Preserve the existing
            // optics textures, current range and all per-water parameters.
            sunVsmColourPass_=true;
            const auto seed=ssrFrameSeed_;
            uploadFrameUniforms(false);ssrFrameSeed_=seed;
            const uint32_t drawCount=count?count:(item.waterIndexCount?item.waterIndexCount:item.mesh->indexCount);
            if(sunVsmColourResourcesCurrent()&&dev_->setPipelineChecked(waterVsmPipe)&&
               bindSunVsmReceiverTextures()&&bindMeshDrawState(item)){
                dev_->setVertexBuffer(item.mesh->vb);dev_->setIndexBuffer(item.mesh->ib);
                encodedVirtual=dev_->drawIndexedChecked(drawCount,item.waterFirstIndex,0,1,true);
            }
            closeSunVsmColour();
            if(!dev_->gpuHealthy())return;
            dev_->setPipeline(blendPipe);boundBlendPipe=blendPipe;
            uploadFrameUniforms(false);ssrFrameSeed_=seed;
            if(encodedVirtual){
                ++sunVsmLightingStats_.waterDraws;++drawCalls_;
                profile_.cameraMeshTriangles+=uint64_t(drawCount)/3;
            }else ++sunVsmLightingStats_.pipelineFallbacks;
        }
        bool lite=false;
        if(!encodedVirtual){
        if(liteRoute&&blendPipe.id==mobileBlendPipe_.id){
            NereidMobileLitePacket packet;
            packet.markedWater=(item.flags&kDrawWaterSurface)!=0;
            packet.cascade=(item.flags&kDrawNereidCascade)!=0;
            packet.localFlowTexture=item.waterFlow.available();
            packet.interiorVolumes=liteInterior;
            packet.rapidIntensity=item.waterHydraulics.z;
            packet.currentX=item.waterHydraulics.x;packet.currentZ=item.waterHydraulics.y;
            packet.foamDepth=item.color.y;
            lite=nereidMobileLiteEligible(packet)&&item.color.w<0.99f;
            lite?++mobileLiteDraws_:++mobileLiteFallbackDraws_;
        }
        if(blendPipe.id==mobileBlendPipe_.id)selectBlendPipe(lite?mobileLitePipe_:mobileBlendPipe_);
        packLiteRipples_=lite;
        drawItem(item,count);
        packLiteRipples_=false;
        if(sunVsmColourRequested_&&drawCalls_!=before)++sunVsmLightingStats_.conventionalWaterDraws;
        }
        if(drawCalls_!=before) {
            nereidCaptureControlStats_.drawn+=sourceRanges;
            ++nereidCaptureControlStats_.encodedDraws;
            nereidCaptureControlStats_.encodedTriangles+=uint64_t(
                count?count:(item.waterIndexCount?item.waterIndexCount:item.mesh->indexCount))/3;
        }
    };
    // Only consecutive surviving ranges with exactly the same draw state
    // can share an indexed call. Keep debug draw IDs and all source packets.
    // Per-item GPU masks are not valid for merged geometry ranges.
    const bool batchWater=nereidRangeBatchingEnabled_&&!rippleCullMask_.valid()&&!rippleSelectionTexture_.valid()&&!drawCallDebug_&&studioDebugMode_==0;
    const DrawItem* pending=nullptr;
    uint32_t pendingCount=0,pendingRanges=0;
    const auto flushWater=[&] {
        if(!pending)return;
        encodeWater(*pending,pendingCount,pendingRanges);
        pending=nullptr;pendingCount=pendingRanges=0;
    };
    for (auto& it : items_) {
        if (it.color.w >= 0.99f) {flushWater();continue;}
        const bool water=(it.flags&kDrawWaterSurface)!=0;
        // Per-view decision AFTER packet capture. Reflections, residency and
        // retained secondary camera geometry are not filtered here.
        if (water && nereidRangeCullingEnabled_ &&
            !nereidRangeVisible(it.waterBounds,it.model,viewProj_,clipDepthZeroToOne())) {
            flushWater();
            if(it.waterFlow.validForReplay())++nereidCaptureControlStats_.culled;
            continue;
        }
        if (water && nereidCaptureOnlyDiagnostic_) {
            flushWater();
            if (it.waterFlow.validForReplay()) ++nereidCaptureControlStats_.skipped;
            continue;
        }
        if(!water) {
            flushWater();prepareBlend();selectBlendPipe(blendPipe);drawItem(it);continue;
        }
        const bool candidate=batchWater&&it.waterBounds.valid&&it.waterIndexCount&&
            it.waterFlow.validForReplay();
        if(candidate&&pending&&sameNereidRangeState(*pending,it)&&
           extendNereidIndexRange(pending->waterFirstIndex,pendingCount,
                                 it.waterFirstIndex,it.waterIndexCount,it.mesh->indexCount)) {
            ++pendingRanges;continue;
        }
        flushWater();
        if(candidate) {
            pending=&it;pendingCount=it.waterIndexCount;pendingRanges=1;
        }else encodeWater(it,0,1);
    }
    flushWater();
    if(mobileLitePipe_.valid()&&!mobileLiteReported_&&mobileLiteDraws_+mobileLiteFallbackDraws_>0){
        mobileLiteReported_=true;   // once: which route the first NEREID water frame took
        std::fprintf(stderr,"[nereid] mobile lite route: lite draws %llu, mobile draws %llu\n",
                     static_cast<unsigned long long>(mobileLiteDraws_),static_cast<unsigned long long>(mobileLiteFallbackDraws_));
    }
    retireRippleAtlas(); // slot fence protects immutable payload across views
    cpuSection("main.transparentModels");
    const uint32_t blendedStart = profile_.triangles[2];
    renderModels(2);
    macroSlabCaptureReady_=false; // borrow ends with this main colour phase
    profile_.cameraModelTriangles += uint32_t(profile_.triangles[2] - blendedStart);
    renderModels(4);   // transparent objects (kDrawTransparent) write their depth now: later ground layers stay under them
    cpuSection("main.overlays");
    lights.drawHalos(viewProj_);   // additive glows, depth-tested against the scene
    // custom renderers (sprites) after translucent meshes: they don't write depth, so water drawn
    // later would tint them; overlays (fog of war, markers) still come on top
    for (auto& fn : custom_) fn(*dev_);
    if (!tris_.empty()) {
        dev_->updateBuffer(triVB_, tris_.data(), tris_.size() * sizeof(ColorVertex));
        dev_->setPipeline(triPipe_);
        uploadFrameUniforms(false);
        dev_->setVertexBuffer(triVB_);
        dev_->draw(uint32_t(tris_.size()));
        ++drawCalls_;
        profile_.cameraOverlayTriangles += uint64_t(tris_.size()) / 3;
    }
    if (!lines_.empty()) {
        dev_->updateBuffer(lineVB_, lines_.data(), lines_.size() * sizeof(ColorVertex));
        dev_->setPipeline(linePipe_);
        uploadFrameUniforms(false);
        dev_->setVertexBuffer(lineVB_);
        dev_->draw(uint32_t(lines_.size()));
        ++drawCalls_;
    }
    if (sceneSelectionOutline_) renderSelectionOutline(mainPass, sw, sh);
    // Ray tracing debug view: over the display image (after PRISMA), else over the scene.
    if (rtScene_ && rtDebugView_ != RtDebugView::Off) {
        if (post_) displayDraws_.push_back([this](gfx::Device& d, gfx::TextureHandle, int w, int h) { drawRayTracingDebug(d, w, h); });
        else drawRayTracingDebug(*dev_, sw, sh);
    }
    // RT reflections: the hit lighting is the frame's final raster light data (selected lights, light map
    // rendered this frame, dynamic GI overlay); republish before the post chain resolves.
    if (rtPublished && post_) refreshRayTracedReflectionLights(post_);
}


bool Renderer3D::initSelectionOutline() {
    if (!dev_) return false;
    gfx::ShaderDesc shader;
    shader.glslVertex = selection_outline::kVertex;
    shader.glslFragment = selection_outline::kFragment;
    shader.msl = selection_outline::kMetal;
    shader.textureSlots = 1;
    shader.uniformSlots = 1;
    shader.label = "scene selection edge";
    sceneSelectionEdgeShader_ = dev_->createShader(shader);
    if (!sceneSelectionEdgeShader_.valid()) return false;
    gfx::PipelineDesc pd;
    pd.shader = sceneSelectionEdgeShader_;
    pd.attrs[0] = {0, gfx::VertexFormat::Float2, 0};
    pd.attrCount = 1;
    pd.stride = 2 * sizeof(float);
    pd.indexType = gfx::IndexType::None;
    pd.cull = gfx::CullMode::None;
    pd.blend = gfx::BlendMode::Alpha;
    pd.depthTest = false;
    pd.depthWrite = false;
    pd.colorFormat = gfx::PixelFormat::RGBA8;
    pd.label = "scene selection edge RGBA8";
    sceneSelectionEdgePipe8_ = dev_->createPipeline(pd);
    pd.colorFormat = gfx::PixelFormat::RGBA16F;
    pd.label = "scene selection edge HDR";
    sceneSelectionEdgePipeHdr_ = dev_->createPipeline(pd);
    // Mask primitives with their REAL geometry, but never modify the scene
    // depth. The same depth buffer is reused to hide occluded silhouettes.
    gfx::PipelineDesc primitiveMask;
    primitiveMask.shader = litShader_;
    primitiveMask.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
    primitiveMask.attrs[1] = {1, gfx::VertexFormat::Float3, 12};
    primitiveMask.attrs[2] = {2, gfx::VertexFormat::UByte4N, 24};
    primitiveMask.attrCount = 3;
    primitiveMask.stride = sizeof(MeshVertex);
    primitiveMask.indexType = gfx::IndexType::UInt32;
    primitiveMask.depthTest = true;
    primitiveMask.depthWrite = false;
    primitiveMask.colorFormat = gfx::PixelFormat::RGBA8;
    primitiveMask.label = "selection primitive mask depth read-only";
    sceneSelectionPrimitiveMaskPipe_ = dev_->createPipeline(primitiveMask);
    const float triangle[6] = {-1, -1, 3, -1, -1, 3};
    gfx::BufferDesc bd;
    bd.data = triangle;
    bd.size = sizeof triangle;
    bd.label = "scene selection edge fullscreen triangle";
    sceneSelectionTriangle_ = dev_->createBuffer(bd);
    return sceneSelectionEdgePipe8_.valid() && sceneSelectionTriangle_.valid();
}

void Renderer3D::renderSelectionOutline(const gfx::PassDesc& mainPass,
                                        int width, int height) {
    if (!dev_ || !mainPass.colorTarget.valid() || !mainPass.depthTarget.valid() ||
        !sceneSelectionTriangle_.valid() || width <= 0 || height <= 0)
        return;
    const gfx::PipelineHandle edgePipeline = hdrFrame_
        ? sceneSelectionEdgePipeHdr_ : sceneSelectionEdgePipe8_;
    if (!edgePipeline.valid()) return;
    bool any = false;
    for (const auto& item : modelItems_) if (item.outline.w > 0 && item.inView) {
        any = true;
        break;
    }
    if (!any) for (const auto& item : items_) if (item.selection.w > 0) {
        any = true;
        break;
    }
    if (!any) return;

    if(!sceneSelectionMask_.valid() ||
       sceneSelectionWidth_!=width || sceneSelectionHeight_!=height) {
        gfx::TextureDesc td;
        td.width=width;td.height=height;
        td.format=gfx::PixelFormat::RGBA8;
        td.renderTarget=true;
        td.filter=gfx::Filter::Nearest;
        td.label="Scene selected-object depth-tested mask";
        const auto replacement=dev_->createTexture(td);
        if(!replacement.valid())return; // keep old mask for its in-flight work
        retireRenderTargets(sceneSelectionMask_);
        sceneSelectionMask_=replacement;
        sceneSelectionWidth_=width;
        sceneSelectionHeight_=height;
    }
    if (!sceneSelectionMask_.valid()) return;

    // Renderer3D::render normally leaves the main pass open. Temporarily
    // suspend it, draw visible selected geometry using the same scene depth,
    // then resume the colour pass WITHOUT clearing its contents or depth.
    dev_->endPass();
    gfx::PassDesc mask;
    mask.colorTarget = sceneSelectionMask_;
    mask.depthTarget = mainPass.depthTarget;
    mask.clearColor[0] = mask.clearColor[1] = mask.clearColor[2] =
        mask.clearColor[3] = 0.0f;
    mask.clearDepthEnabled = false;
    dev_->beginPass(mask);
    dev_->setViewport({0, 0, width, height});

    // Existing model skin/morph/LOD pipelines draw a second pass with zero
    // normal displacement. Cull backfaces and do not write the scene depth.
    selectionMaskPass_ = true;
    uploadFrameUniforms(false);
    renderModels(3);
    selectionMaskPass_ = false;

    // Primitive previews use their original geometry, not bounding-box lines.
    bool bound = false;
    for (const auto& item : items_) {
        if (item.selection.w <= 0 || !item.mesh || !item.mesh->vb.valid())
            continue;
        if (!bound) {
            if (!sceneSelectionPrimitiveMaskPipe_.valid()) break;
            dev_->setPipeline(sceneSelectionPrimitiveMaskPipe_);
            uploadFrameUniforms(false);
            bound = true;
        }
        DrawUniforms u{};
        std::memcpy(u.model, item.model.m, sizeof u.model);
        u.color[0] = item.selection.x;
        u.color[1] = item.selection.y;
        u.color[2] = item.selection.z;
        u.color[3] = 1.0f;
        u.params[0] = 2.0f;  // existing solid unlit/diagnostic branch
        dev_->setUniforms(0, &u, sizeof u);
        dev_->setVertexBuffer(item.mesh->vb);
        dev_->setIndexBuffer(item.mesh->ib);
        dev_->drawIndexed(item.mesh->indexCount);
        ++drawCalls_;
    }
    dev_->endPass();

    gfx::PassDesc resume = mainPass;
    resume.clearColorEnabled = false;
    resume.clearDepthEnabled = false;
    dev_->beginPass(resume);
    dev_->setViewport({0, 0, width, height});

    dev_->setPipeline(edgePipeline);
    dev_->setVertexBuffer(sceneSelectionTriangle_);
    const float params[4] = {
        1.0f / float(width), 1.0f / float(height),
        dev_->info().renderTargetFlipY ? 1.0f : 0.0f, 0.0f
    };
    dev_->setUniforms(0, params, sizeof params);
    dev_->setTexture(0, sceneSelectionMask_);
    dev_->draw(3);
    ++drawCalls_;
}


// ---- Shared surface G-buffer (rt/materials stage 3, SurfaceGBuffer.h).
bool Renderer3D::prepareAoMotionRows(const hybrid::HybridAoMotionRasterRequest& request) {
    aoMotionRows_.clear();aoMotionPreviousPoses_.clear();
    for(auto& it:modelItems_)it.opaqueAoMotionRow=0;
    if(!request.valid()||modelItems_.size()>request.maxRows||!aoMotionNextSurfaceId_)return false;
    const auto viewKey=std::make_pair(request.world,request.camera);
    auto view=aoMotionViews_.find(viewKey);
    if(view==aoMotionViews_.end()){
        if(aoMotionViews_.size()>=4)aoMotionViews_.erase(aoMotionViews_.begin());
        view=aoMotionViews_.try_emplace(viewKey).first;
    }
    auto& history=view->second;
    const bool consecutive=history.epoch==request.epoch&&history.revision==request.sceneRevision&&
        history.sequence!=UINT64_MAX&&request.sequence==history.sequence+1;
    std::map<AoMotionKey,AoMotionRigidPose> current;
    auto affine=[](const mat4& a){
        for(float x:a.m)if(!std::isfinite(x))return false;
        if(std::abs(a.at(3,0))>1e-5f||std::abs(a.at(3,1))>1e-5f||std::abs(a.at(3,2))>1e-5f||std::abs(a.at(3,3)-1)>1e-5f)return false;
        const float3 x{a.m[0],a.m[1],a.m[2]},y{a.m[4],a.m[5],a.m[6]},z{a.m[8],a.m[9],a.m[10]};
        return std::abs(dot(x,cross(y,z)))>1e-8f;
    };
    auto properRigid=[&](const mat4& a){
        if(!affine(a))return false;
        const float3 x{a.m[0],a.m[1],a.m[2]},y{a.m[4],a.m[5],a.m[6]},z{a.m[8],a.m[9],a.m[10]};
        return std::abs(dot(x,x)-1)<1e-3f&&std::abs(dot(y,y)-1)<1e-3f&&std::abs(dot(z,z)-1)<1e-3f&&
            std::abs(dot(x,y))<1e-3f&&std::abs(dot(x,z))<1e-3f&&std::abs(dot(y,z))<1e-3f&&dot(x,cross(y,z))>0.999f;
    };
    uint32_t deformedCount=0;
    for(auto& it:modelItems_){
        const bool deformed=it.joints>=0||it.baked||it.morph>=0;
        if(!it.motionPersistentId||it.motionNodeIndex<0||(!it.rigid&&!deformed)||!it.inView||!it.model||!it.prim||!it.mat||
           it.vertexOverride.valid()||it.displacedVertexSource||
           it.model->geometry||it.gpuIndexed.valid()||it.gpuLodAvailable||it.paletteMaterials||it.materialRole||it.shadowRole==2||
           it.gi||it.mat->shaderGraph||it.mat->transparent||it.mat->alpha!=AlphaMode::Opaque||
           (it.flags&kDrawTransparent)||it.tint.w<0.99f||it.dissolve>0||it.lodThreshold<1||it.lodInvert||!it.indexCount||!affine(it.world))continue;
        if(!deformed&&it.prim->morphTargets)continue;
        std::shared_ptr<AoMotionDeformedPose> deformation;
        if(deformed){
            // Reuse the exact current palette/sparse channel ABI. Normal-map
            // filtering, graph displacement and material variants with
            // conflicting U6/U7 remain raw AO rather than approximating.
            if(!request.includeDeformed||deformedCount>=request.maxDeformedRows||it.mat->normalTex>=0||it.mat->doubleSided||
               dynamicGiAtlas_.valid()||modelEnvironment_.valid()||it.prim->jointPalette.size()>80||
               (it.baked&&(!it.model->baked.tex.valid()||it.joints>=0)))continue;
            deformation=std::make_shared<AoMotionDeformedPose>();
            auto& d=*deformation;d.skinned=it.joints>=0;d.baked=it.baked;d.morphed=it.morph>=0;
            std::memcpy(d.pose.world,it.world.m,sizeof d.pose.world);
            d.pose.flags[0]=1.f;
            if(d.skinned){
                if(size_t(it.joints)+960>jointData_.size())continue;
                std::memcpy(d.pose.joints,jointData_.data()+it.joints,sizeof d.pose.joints);
                bool valid=true;for(float x:d.pose.joints)if(!std::isfinite(x))valid=false;
                if(!valid)continue;
            }
            if(d.baked){
                d.bakedAtlas=it.model->baked.tex;
                if(!(it.anim.x>=0&&it.anim.y>=0&&it.anim.x<float(it.model->baked.rows)&&it.anim.y<float(it.model->baked.rows)&&it.anim.z>=0&&it.anim.z<=1))continue;
                d.pose.anim[0]=it.anim.x;d.pose.anim[1]=it.anim.y;d.pose.anim[2]=it.anim.z;d.pose.anim[3]=it.anim.w;
            }
            if(d.morphed){
                if(it.prim->morphTargets<=0||it.prim->morphTargets>64||!it.model->morphTex.valid()||it.model->morphTexWidth<=0||size_t(it.morph)+129>morphData_.size())continue;
                d.morphAtlas=it.model->morphTex;
                auto* m=d.morph.values;std::memcpy(m,morphData_.data()+it.morph,128*sizeof(float));
                m[128]=float(it.prim->morphTexel);m[129]=float(it.prim->firstVertex);m[130]=float(it.prim->vertexCount);
                m[131]=float(it.prim->morphTargets);m[132]=float(it.model->morphTexWidth);m[133]=morphData_[size_t(it.morph)+128];
                bool valid=m[133]>=0&&m[133]<=64&&m[133]==std::floor(m[133]);
                for(unsigned j=0;valid&&j<unsigned(m[133]);++j)valid=std::isfinite(m[j])&&m[64+j]>=0&&m[64+j]<m[131]&&m[64+j]==std::floor(m[64+j]);
                if(!valid)continue;
            }
            ++deformedCount;
        }
        const AoMotionKey key{it.motionPersistentId,it.motionNodeIndex,it.meshIndex,it.primitiveIndex};
        if(current.count(key)){aoMotionRows_.clear();aoMotionPreviousPoses_.clear();history={};return false;} // ambiguous stable identity: reject view
        AoMotionRigidPose pose{it.model,it.mat,it.world,it.model->geometryRevision,it.model->materialRevision,it.firstIndex,it.indexCount,0,deformation};
        std::shared_ptr<const AoMotionDeformedPose> previousDeformation;
        hybrid::HybridAoRigidMotionRow row{};row.flags[1]=deformed?1u:0u;
        const auto old=history.previous.find(key);
        if(consecutive&&old!=history.previous.end()){
            const auto& b=old->second;
            if(b.model==pose.model&&b.material==pose.material&&b.geometryRevision==pose.geometryRevision&&b.materialRevision==pose.materialRevision&&
               b.firstIndex==pose.firstIndex&&b.indexCount==pose.indexCount&&bool(b.deformation)==bool(pose.deformation)){
                if(deformed){
                    const auto& a=*pose.deformation;const auto& prev=*b.deformation;
                    if(a.skinned==prev.skinned&&a.baked==prev.baked&&a.morphed==prev.morphed&&
                       a.bakedAtlas==prev.bakedAtlas&&a.morphAtlas==prev.morphAtlas&&
                       (!a.morphed||std::memcmp(a.morph.values+128,prev.morph.values+128,5*sizeof(float))==0)){
                        pose.surfaceId=b.surfaceId;previousDeformation=b.deformation;row.flags[0]=1;
                    }
                }else{
                    pose.surfaceId=b.surfaceId;
                    const auto transform=b.world*pose.world.inverse();
                    if(properRigid(transform)){
                        std::memcpy(row.previousFromCurrent,transform.m,sizeof row.previousFromCurrent);row.flags[0]=1;
                    }
                }
            }
        }
        if(!pose.surfaceId){
            if(!aoMotionNextSurfaceId_){aoMotionRows_.clear();history={};return false;}
            pose.surfaceId=aoMotionNextSurfaceId_++;
        }
        row.identity[0]=uint32_t(it.motionPersistentId);row.identity[1]=uint32_t(it.motionPersistentId>>32);
        row.identity[2]=pose.surfaceId;row.identity[3]=1; // unique serial never reused before renderer reset
        current.emplace(key,pose);aoMotionRows_.push_back(row);aoMotionPreviousPoses_.push_back(std::move(previousDeformation));
        it.opaqueAoMotionRow=uint32_t(aoMotionRows_.size());
    }
    history.epoch=request.epoch;history.revision=request.sceneRevision;history.sequence=request.sequence;history.previous=std::move(current);
    return !aoMotionRows_.empty();
}

void Renderer3D::resetAoReplay(){
    aoReplayCapture_=aoReplayComplete_=aoReplayExecuting_=aoReplayMotion_=aoReplayDeformed_=false;
    aoReplayBatches_.clear();aoReplayIndices_.clear();aoReplayTriangles_=0;aoReplayLimits_={};
}
bool Renderer3D::prepareAoReplay(const hybrid::HybridAoReflectionReplayRequest& limits){
    if(!limits.valid())return false;
    try{aoReplayBatches_.reserve(limits.maxDraws);aoReplayIndices_.reserve(limits.maxInstances);}
    catch(...){return false;}
    aoReplayLimits_=limits;aoReplayComplete_=true;return true;
}
void Renderer3D::recordAoReplay(const uint32_t* items,uint32_t count){
    if(!aoReplayCapture_||!aoReplayComplete_)return;
    if(!count||!items||items[0]>=modelItems_.size()){aoReplayComplete_=false;return;}
    const auto& it=modelItems_[items[0]];
    const uint64_t triangles=uint64_t(it.indexCount/3)*count;
    if(aoReplayBatches_.size()>=aoReplayLimits_.maxDraws||
       count>aoReplayLimits_.maxInstances-aoReplayIndices_.size()||
       triangles>aoReplayLimits_.triangleBudget-aoReplayTriangles_){aoReplayComplete_=false;return;}
    for(uint32_t i=0;i<count;++i)if(items[i]>=modelItems_.size()){aoReplayComplete_=false;return;}
    aoReplayBatches_.push_back({uint32_t(aoReplayIndices_.size()),count,it.firstIndex,it.indexCount});
    aoReplayIndices_.insert(aoReplayIndices_.end(),items,items+count);
    aoReplayTriangles_+=triangles;
}
bool Renderer3D::executeAoReplay(gfx::TextureHandle depth,int w,int h){
    auto& st=surfaceGBufferStatus_;
    if(!aoReplayComplete_||aoReplayBatches_.empty()||!aoReplaySurface_.valid()||!dev_->gpuHealthy()){
        st.aoReplayReason="opaque replay incomplete or over budget";return false;
    }
    gfx::RenderTargetPassDesc mrt{};
    mrt.colorCount=aoReplayMotion_?4:3;
    mrt.colors[0].texture=indirectDiffuseOutput_;
    mrt.colors[1].texture=aoReplaySurface_;
    mrt.colors[2].texture=indirectDiffuseGBuffer_;mrt.colors[2].clearColor[3]=-1.f;
    if(aoReplayMotion_)mrt.colors[3].texture=aoMotionIdentity_;
    mrt.depth.texture=depth;mrt.depth.clear=false;
    bool opened=dev_->beginRenderTargets(mrt);
    if(!opened&&aoReplayMotion_){
        aoMotionRasterBroken_=true;aoReplayMotion_=aoReplayDeformed_=false;
        mrt.colors[3]={};mrt.colorCount=3;opened=dev_->beginRenderTargets(mrt);
    }
    if(!opened){st.aoReplayReason="AO replay MRT unavailable";return false;}
    aoReplayExecuting_=surfaceGBufferPass_=indirectDiffuseGBufferPass_=true;
    aoMotionRasterPass_=aoReplayMotion_;aoMotionDeformedRasterPass_=aoReplayDeformed_;
    dev_->setViewport({0,0,w,h});uploadFrameUniforms(false);bindShadowMap(0);
    currentPipe_={};lastItem_=nullptr;
    bool ok=true;
    for(const auto& batch:aoReplayBatches_){
        const auto* indices=aoReplayIndices_.data()+batch.offset;
        auto& item=modelItems_[indices[0]];
        const uint32_t oldFirst=item.firstIndex,oldCount=item.indexCount;
        item.firstIndex=batch.firstIndex;item.indexCount=batch.indexCount;
        const bool drew=drawModelBatch(indices,batch.count,1);
        item.firstIndex=oldFirst;item.indexCount=oldCount;
        if(!drew){ok=false;break;}
        ++st.aoReplayDraws;st.aoReplayTriangles+=uint64_t(batch.indexCount/3)*batch.count;
    }
    dev_->endPass();
    aoReplayExecuting_=surfaceGBufferPass_=indirectDiffuseGBufferPass_=aoMotionRasterPass_=aoMotionDeformedRasterPass_=false;
    currentPipe_={};lastItem_=nullptr;
    st.aoReplayEncoded=ok&&dev_->gpuHealthy()&&!indirectDiffuseGBufferBroken_&&!(aoReplayMotion_&&aoMotionRasterBroken_);
    if(!st.aoReplayEncoded)st.aoReplayReason="AO replay shader/draw failed";
    return st.aoReplayEncoded;
}

bool Renderer3D::beginSurfaceGBufferPass(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h) {
    SurfaceGBufferStatus& st = surfaceGBufferStatus_;
    st = {};resetAoReplay();customAoReplayFailed_=false;
    st.requested = surfaceGBufferRequested_ || (post_ && post_->wantsSurfaceGBuffer());
    // RT reflections also need the specular G-buffer (W, E) of the same pass (SurfaceGBuffer.h).
    const bool specular = post_ && post_->wantsSpecularGBuffer();
    const uint64_t indirectBudget=post_?post_->opaqueIndirectDiffuseTargetBudget():0;
    // Preserve primary W/E and surface; only replay AO on a separate MRT
    // when the bounded depth-equal path is admitted.
    const auto replay=specular&&post_?post_->opaqueAoReflectionReplayRequest():hybrid::HybridAoReflectionReplayRequest{};
    st.aoReplayRequested=specular&&indirectBudget!=0;
    bool indirect=(!specular||(dev_->supportsExactDepthReplay()&&replay.admits(w,h))) && indirectBudget && !indirectDiffuseGBufferBroken_ && !drawCallDebug_ && studioDebugMode_<2 &&
        dev_->supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D) &&
        w>0 && h>0 && w<=16384 && h<=16384 && uint64_t(w)*uint64_t(h)<=indirectBudget/16;
    // Initial custom receivers use the native exact-depth three-colour
    // pass only, not the independent specular or motion replay.
    if(!customAoReplays_.empty()&&(specular||!dev_->supportsExactDepthReplay()))
        indirect=false;
    st.requested = st.requested || specular || indirect;
    auto retireIndirect=[&](){
        retireRenderTargets(indirectDiffuseGBuffer_,indirectDiffuseOutput_);retireRenderTargets(aoReplaySurface_);
        indirectDiffuseGBuffer_=indirectDiffuseOutput_=aoReplaySurface_={};
    };
    if(!indirect){retireIndirect();retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};}
    if(!specular&&aoReplaySurface_.valid()){retireRenderTargets(aoReplaySurface_);aoReplaySurface_={};}
    if(st.aoReplayRequested&&!indirect)st.aoReplayReason="combined replay not admitted by capability or budget";
    if (!specular) for (auto& t : specularGBuffer_) if (t.valid()) { retireRenderTargets(t); t = {}; }
    if (!st.requested) {
        // Nobody asks: no texture is kept (zero memory), no pass split, unchanged shaders.
        if (surfaceGBuffer_.valid()) { retireRenderTargets(surfaceGBuffer_); surfaceGBuffer_ = {}; surfaceGBufferW_ = surfaceGBufferH_ = 0; }
        return false;
    }
    auto refuse = [&](const char* why) {
        st.reason = why;
        if (post_) { post_->acceptSurfaceGBuffer({}, 0, 0); if (specular) post_->acceptSpecularGBuffer({}, {}, 0, 0); }
        return false;
    };
    if (!hdrFrame_) return refuse("surface G-buffer needs an HDR (RGBA16F) post-process scene target");
    if (surfaceGBufferBroken_) return refuse("surface G-buffer model pipeline unavailable (see modelError)");
    if (!dev_->supportsRenderTargetPasses()) return refuse("device has no multi-target render passes");
    if (!color.valid() || !depth.valid() || w <= 0 || h <= 0) return refuse("scene renders directly to the screen");
    if (!surfaceGBuffer_.valid() || surfaceGBufferW_ != w || surfaceGBufferH_ != h) {
        gfx::TextureDesc td;
        td.width = w; td.height = h;
        td.format = gfx::PixelFormat::RGBA16F;
        td.renderTarget = true;
        td.filter = gfx::Filter::Nearest;
        td.label = "surface G-buffer (oct normal, roughness, metallic)";
        const gfx::TextureHandle next = dev_->createTexture(td);
        if (!next.valid()) return refuse("surface G-buffer allocation failed");
        if (surfaceGBuffer_.valid()) retireRenderTargets(surfaceGBuffer_);
        surfaceGBuffer_ = next; surfaceGBufferW_ = w; surfaceGBufferH_ = h;
        for (auto& t : specularGBuffer_) if (t.valid()) { retireRenderTargets(t); t = {}; }   // size follows
        retireIndirect();retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};
    }
    if (specular) {
        static const char* labels[2] = {"specular G-buffer (split-sum weight W)", "specular G-buffer (environment specular E)"};
        for (int i = 0; i < 2; ++i) {
            if (specularGBuffer_[i].valid()) continue;
            gfx::TextureDesc td;
            td.width = w; td.height = h;
            td.format = gfx::PixelFormat::RGBA16F;
            td.renderTarget = true;
            td.filter = gfx::Filter::Nearest;
            td.label = labels[i];
            specularGBuffer_[i] = dev_->createTexture(td);
            if (!specularGBuffer_[i].valid()) return refuse("specular G-buffer allocation failed");
        }
    }
    if(indirect && (!indirectDiffuseGBuffer_.valid() || !indirectDiffuseOutput_.valid())) {
        retireIndirect();
        gfx::TextureDesc td{};td.width=w;td.height=h;td.format=gfx::PixelFormat::RGBA16F;
        td.renderTarget=true;td.filter=gfx::Filter::Nearest;td.label="opaque indirect diffuse lobe";
        indirectDiffuseGBuffer_=dev_->createTexture(td);
        td.storage=true;td.label="opaque native AO HDR output";
        if(indirectDiffuseGBuffer_.valid())indirectDiffuseOutput_=dev_->createTexture(td);
        if(!indirectDiffuseGBuffer_.valid()||!indirectDiffuseOutput_.valid()){retireIndirect();indirect=false;}
    }
    if(specular&&indirect){
        if(!aoReplaySurface_.valid()){
            gfx::TextureDesc td{};td.width=w;td.height=h;td.format=gfx::PixelFormat::RGBA16F;td.renderTarget=true;td.filter=gfx::Filter::Nearest;td.label="AO replay surface";
            aoReplaySurface_=dev_->createTexture(td);
        }
        if(!aoReplaySurface_.valid()||!prepareAoReplay(replay)){retireIndirect();indirect=false;st.aoReplayReason="AO replay resources unavailable";}
    }
    const auto motionRequest=indirect&&post_?post_->opaqueAoMotionRasterRequest(w,h):hybrid::HybridAoMotionRasterRequest{};
    bool motion=indirect&&customAoReplays_.empty()&&!aoMotionRasterBroken_&&motionRequest.valid()&&uint64_t(w)*uint64_t(h)<=motionRequest.targetBudget/motionRequest.targetStride()&&
        (!motionRequest.includeDeformed||dev_->supports(gfx::PixelFormat::RGBA32F))&&prepareAoMotionRows(motionRequest);
    if(motion&&aoMotionIdentity_.valid()&&aoMotionIdentityFloat32_!=motionRequest.includeDeformed){retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};}
    if(motion&&!aoMotionIdentity_.valid()){
        gfx::TextureDesc td{};td.width=w;td.height=h;td.format=motionRequest.includeDeformed?gfx::PixelFormat::RGBA32F:gfx::PixelFormat::RGBA16F;td.renderTarget=true;
        td.filter=gfx::Filter::Nearest;td.label="opaque AO exact motion row";
        aoMotionIdentity_=dev_->createTexture(td);motion=aoMotionIdentity_.valid();aoMotionIdentityFloat32_=motion&&motionRequest.includeDeformed;
    }
    if(!motion){retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};}
    gfx::RenderTargetPassDesc mrt;
    mrt.colorCount = (specular||motion) ? 4 : indirect ? 3 : 2;
    mrt.colors[0].texture = color; mrt.colors[0].clear = false;
    mrt.colors[1].texture = surfaceGBuffer_; mrt.colors[1].clear = true;
    if (specular) {
        mrt.colors[2].texture = specularGBuffer_[0]; mrt.colors[2].clear = true;
        mrt.colors[3].texture = specularGBuffer_[1]; mrt.colors[3].clear = true;
    }
    if(indirect&&!specular){
        mrt.colors[2].texture=indirectDiffuseGBuffer_;mrt.colors[2].clear=true;
        mrt.colors[2].clearColor[3]=-1.0f;
    }
    if(motion&&!specular){mrt.colors[3].texture=aoMotionIdentity_;mrt.colors[3].clear=true;}
    mrt.depth.texture = depth; mrt.depth.clear = false;
    dev_->endPass();
    bool opened=dev_->beginRenderTargets(mrt);
    if(!opened&&motion&&!specular){
        aoMotionRasterBroken_=true;motion=false;mrt.colors[3]={};mrt.colorCount=3;
        opened=dev_->beginRenderTargets(mrt);
    }
    if(!opened&&indirect&&!specular){
        // Isolate failures of the new third attachment from established MRT.
        indirectDiffuseGBufferBroken_=true;indirect=false;
        mrt.colors[2]={};mrt.colorCount=2;
        opened=dev_->beginRenderTargets(mrt);
    }
    if (!opened) {
        // Failure leaves no pass open: resume the scene pass exactly as before (no clears).
        gfx::PassDesc resume; resume.colorTarget = color; resume.depthTarget = depth;
        resume.clearColorEnabled = false; resume.clearDepthEnabled = false;
        dev_->beginPass(resume);
        dev_->setViewport({0, 0, w, h});
        uploadFrameUniforms(false);
        bindShadowMap(0);
        return refuse("multi-target pass rejected by the device");
    }
    dev_->setViewport({0, 0, w, h});
    // A new render encoder starts without bindings (Metal): restore the frame state models read.
    uploadFrameUniforms(false);
    bindShadowMap(0);
    surfaceGBufferPass_ = true;
    specularGBufferPass_ = specular;
    aoReplayCapture_=specular&&indirect;aoReplayMotion_=aoReplayCapture_&&motion;aoReplayDeformed_=aoReplayMotion_&&motionRequest.includeDeformed;
    indirectDiffuseGBufferPass_=indirect&&!specular;aoMotionRasterPass_=motion&&!specular;aoMotionDeformedRasterPass_=aoMotionRasterPass_&&motionRequest.includeDeformed;
    if(indirectDiffuseGBufferPass_&&!customAoReplays_.empty()){
        for(auto& draw:customAoReplays_){
            try{
                if(!draw(*dev_)||!dev_->gpuHealthy()){customAoReplayFailed_=true;break;}
            }catch(...){customAoReplayFailed_=true;break;}
        }
        uploadFrameUniforms(false);bindShadowMap(0);
    }
    return true;
}

void Renderer3D::endSurfaceGBufferPass(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h) {
    surfaceGBufferPass_ = false;
    const bool specular = specularGBufferPass_;
    const bool indirect=indirectDiffuseGBufferPass_,motion=aoMotionRasterPass_,joint=aoReplayCapture_;
    aoReplayCapture_=false;
    specularGBufferPass_ = false;indirectDiffuseGBufferPass_=aoMotionRasterPass_=aoMotionDeformedRasterPass_=false;
    dev_->endPass();
    if(joint&&!surfaceGBufferBroken_&&post_&&executeAoReplay(depth,w,h)){
        post_->acceptOpaqueAoReplayReference(surfaceGBuffer_);
        if(aoReplayMotion_)post_->acceptOpaqueAoMotionRaster(aoMotionIdentity_,aoMotionRows_);
        post_->resolveOpaqueIndirectDiffuse(*dev_,color,depth,aoReplaySurface_,indirectDiffuseGBuffer_,indirectDiffuseOutput_,viewProj_,w,h);
        post_->acceptOpaqueAoMotionRaster({},{});post_->acceptOpaqueAoReplayReference({});
    }
    resetAoReplay();
    // The visible opaque fragment wrote the sideband in the same pass.
    // Apply BEFORE the reopened pass draws outlines, mirrors, water,
    // blended geometry and overlays. Never modify them using opaque data.
    if(customAoReplayFailed_)surfaceGBufferStatus_.reason="custom AO receiver replay unavailable";
    if(indirect && !customAoReplayFailed_ && !indirectDiffuseGBufferBroken_ && !(motion&&aoMotionRasterBroken_) && !surfaceGBufferBroken_ && post_){
        if(motion)post_->acceptOpaqueAoMotionRaster(aoMotionIdentity_,aoMotionRows_);
        post_->resolveOpaqueIndirectDiffuse(*dev_,color,depth,surfaceGBuffer_,
            indirectDiffuseGBuffer_,indirectDiffuseOutput_,viewProj_,w,h);
        post_->acceptOpaqueAoMotionRaster({},{});
    }
    aoMotionRows_.clear();aoMotionPreviousPoses_.clear();
    gfx::PassDesc resume; resume.colorTarget = color; resume.depthTarget = depth;
    resume.clearColorEnabled = false; resume.clearDepthEnabled = false;
    dev_->beginPass(resume);
    dev_->setViewport({0, 0, w, h});
    uploadFrameUniforms(false);
    bindShadowMap(0);
    if(indirect&&(indirectDiffuseGBufferBroken_||(motion&&aoMotionRasterBroken_))){
        // Recover opaque models whose new MRT pipeline failed. Replay the
        // opaque phase with the original color pipelines, not blended draws.
        renderModels(1);
        surfaceGBufferStatus_.reason="indirect diffuse MRT pipeline unavailable";
        if(post_)post_->acceptSurfaceGBuffer({},0,0);
        return;
    }
    if(customAoReplayFailed_){
        // Never publish a partial custom receiver attachment as complete.
        if(post_)post_->acceptSurfaceGBuffer({},0,0);
        return;
    }
    surfaceGBufferStatus_.written = true;
    surfaceGBufferStatus_.width = w; surfaceGBufferStatus_.height = h;
    if (post_) post_->acceptSurfaceGBuffer(surfaceGBuffer_, w, h);
    if (post_ && specular) post_->acceptSpecularGBuffer(specularGBuffer_[0], specularGBuffer_[1], w, h);
}

} // namespace aiverse::render
