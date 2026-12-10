// CPU-only contract test, also built with simulated Web storage and opt-out.
#include "engine/render/ModelShaders.h"
#include "engine/render/SubsurfaceShaders.h"
#include "engine/render/SurfaceGBuffer.h"
#include "engine/render/MacroSlabTransmissionShaders.h"
#include "engine/render/MacroParticleMixShaders.h"
#include "engine/render/MacroScreenResolveShaders.h"
#include "engine/render/MacroTileCaptureShaders.h"
#include "engine/render/MacroTileCompositionShaders.h"
#include "engine/render/MacroTileFeatherShaders.h"
#include "engine/render/RtReflectionShadersMetal.h"
#include "engine/render/RtDenoiseShaders.h"
#include "engine/render/LumaWeaveHybridMaterialQuery.h"
#include "engine/render/LumaWeaveHybridAoNativeAssist.h"
#include "engine/render/LumaWeaveHybridAoNativeDiagnostic.h"
#include "engine/render/RtDebugShaders.h"
#include "engine/render/RtDebugShadersMetal.h"
#include "engine/render/GiGpuSmallSceneShaders.h"
#include "engine/render/GiGpuVulkanShaders.h"
#include "engine/fx/SpectraFxCrystalParticleShaders.h"
#include "engine/fx/SpectraFxComputeShaders.h"
#include "engine/fx/SpectraGpuShaders.h"
#include "engine/fx/SpectraParticleDepositShaders.h"
#include "engine/fx/SpectraParticleVolumeShaders.h"
#include "engine/fx/SpectraVolumeParticleSortShaders.h"
#include "engine/fx/SpectraVolumeGpuShaders.h"
#include "engine/fx/SpectraVolumeRenderShaders.h"
#include "engine/fx/SpectraFunctionalRenderShaders.h"
#include "engine/fx/SpectraFxGpuAlphaSort.h"
#include "engine/fx/SpectraFxGpuCompaction.h"
#include "engine/fx/SpectraVolumetricParticleShaders.h"
#include "engine/render/GeometryClipmapMacroCompositeShaders.h"
#include "engine/render/GeometryClipmapMacroReliefShaders.h"
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

using namespace aiverse::render;
static bool unique(std::string_view text,std::string_view anchor) {
    const auto at=text.find(anchor);
    return at!=std::string_view::npos &&
        text.find(anchor,at+anchor.size())==std::string_view::npos;
}
// Web opt-out affects comments, not unsupported native backends.
constexpr const char* kNativeOnlySources[]={
    macro::kScreenResolveMetal,macro::kScreenResolveVulkan,
    macro::kTileCaptureMetal,macro::kTileCaptureVulkan,
    macro::kTileCompositeMetal,macro::kTileCompositeVulkan,
    macro::kTileFeatherMetal,macro::kTileFeatherVulkan,macro::kSlabMsl,
    macro::kAppearanceMsl,macro::kHeightReliefMsl,macro::kCompositeMsl,macro::kCrystalMsl
};
constexpr bool nativeStorageContract(){
    for(const auto* source:kNativeOnlySources){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0')return false;
#else
        if(!source||std::string_view(source).size()<1000)return false;
#endif
    }
    return true;
}
static_assert(nativeStorageContract());
constexpr const char* kNativeRaySources[]={
    rt_debug::kComputeGlsl,rt_debug::kComputeMetal,
    rt_debug::kBlitVertex,rt_debug::kBlitFragment,rt_debug::kBlitMetal,
    gi_gpu::kMetalSmallScene,gi_gpu::kVulkanSmallScene
};
constexpr bool raySourceContract(){
    for(const auto* source:kNativeRaySources){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0')return false;
#else
        if(!source||std::string_view(source).size()<50)return false;
#endif
    }
    return true;
}
static_assert(raySourceContract());
constexpr const char* kSpectraNativeComputeSources[]={
    aiverse::fx::kSpectraFxComputeGLSL,aiverse::fx::kSpectraFxComputeMetal,
    aiverse::fx::kSpectraFxAlphaSortMetal,aiverse::fx::kSpectraFxCompactMetal,
    aiverse::spectra::shaders::kGLSL,aiverse::spectra::shaders::kMetal,
    aiverse::spectra::shaders::kCompactAllocationGLSL,aiverse::spectra::shaders::kCompactAllocationMetal,
    aiverse::spectra::volume::deposition::glsl,aiverse::spectra::volume::deposition::metal,
    aiverse::spectra::volume_coupling::glsl,aiverse::spectra::volume_coupling::metal,
    aiverse::spectra::volume_sort::glsl,aiverse::spectra::volume_sort::metal,
    aiverse::spectra::volume::shaders::kBody,
    aiverse::spectra::volume::render_shaders::kBody,
    aiverse::spectra::volume::render_shaders::kFunctionalSampler
};
constexpr bool spectraComputeStorageContract(){
    for(const auto* source:kSpectraNativeComputeSources){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0')return false;
#else
        if(!source||std::string_view(source).size()<100)return false;
#endif
    }
    return true;
}
static_assert(spectraComputeStorageContract());
constexpr const char* kNativeQuerySources[]={
    rtrefl::kRtGeometryGlsl,rtrefl::kRtGeometryMsl,
    rtrefl::kRtTraversalGlsl,rtrefl::kRtTraversalMsl,
    hybrid::hybridNativeGLSL,hybrid::hybridNativeMetal
};
constexpr bool nativeQueryStorageContract(){
    for(const auto* source:kNativeQuerySources){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0')return false;
#else
        if(!source||std::string_view(source).size()<100)return false;
#endif
    }
    return true;
}
static_assert(nativeQueryStorageContract());
constexpr const char* kNativeAoSources[]={
    hybrid::hybridAoNativeOpaquePackBody,
    hybrid::hybridAoNativeValidityReduceBody,
    hybrid::hybridAoNativeOpaqueQueryGLSL,
    hybrid::hybridAoNativeOpaqueQueryMetal,
    hybrid::hybridAoNativeOpaqueCompareBody,
    hybrid::hybridAoNativePrefixBody,
    hybrid::hybridAoNativeAssistReduceBody,
    hybrid::hybridAoNativeDiagnosticReduceBody
};
constexpr bool nativeAoStorageContract(){
    for(const auto* source:kNativeAoSources){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0')return false;
#else
        if(!source||std::string_view(source).size()<100)return false;
#endif
    }
    return true;
}
static_assert(nativeAoStorageContract());
int main(int argc,char** argv) {
    const std::string nativeAoGenerated[]={
        hybrid::hybridAoNativeOpaquePackMetal(),
        hybrid::hybridAoNativeOpaquePackGLSL(),
        hybrid::hybridAoNativeValidityMetal(),
        hybrid::hybridAoNativeValidityGLSL(),
        hybrid::hybridAoNativeOpaqueCompareMetal(),
        hybrid::hybridAoNativeOpaqueCompareGLSL(),
        hybrid::hybridAoNativePrefixMetal(),
        hybrid::hybridAoNativePrefixGLSL(),
        hybrid::hybridAoNativeDiagnosticReduceMetal(),
        hybrid::hybridAoNativeDiagnosticReduceGLSL()
    };
    for(const auto& source:nativeAoGenerated){
#if defined(__EMSCRIPTEN__)
        if(!source.empty()){
            std::cerr<<"FAIL native AO source generated on Web\n";return 1;
        }
#else
        if(source.size()<100){
            std::cerr<<"FAIL native AO source missing\n";return 1;
        }
#endif
    }
    const char* sharedRtBodies[]={rt::kRtHitGlsl,rt::kRtHitMsl,rtdn::kDnBlock,
        rtdn::kDnHelpers,rtdn::kDnTemporal,rtdn::kDnAtrous,rtdn::kDnUpsample};
    for(const auto* source:sharedRtBodies){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0'){
            std::cerr<<"FAIL native shared RT source retained\n";return 1;
        }
#else
        if(!source||std::string_view(source).size()<100){
            std::cerr<<"FAIL native shared RT source missing\n";return 1;
        }
#endif
    }
    const auto materialGlsl=hybrid::hybridMaterialQueryGLSL(32),
        materialMsl=hybrid::hybridMaterialQueryMetal(32);
    const std::string denoiserSources[]={
        rtdn::dnGlsl(rtdn::kDnTemporal,rtdn::kTemporalIo),
        rtdn::dnGlsl(rtdn::kDnAtrous,rtdn::kAtrousIo),
        rtdn::dnGlsl(rtdn::kDnUpsample,rtdn::kUpsampleIo),
        rtdn::dnMsl(rtdn::kDnTemporal,rtdn::kTemporalIo),
        rtdn::dnMsl(rtdn::kDnAtrous,rtdn::kAtrousIo),
        rtdn::dnMsl(rtdn::kDnUpsample,rtdn::kUpsampleIo)
    };
    for(const auto& source:denoiserSources){
#if defined(__EMSCRIPTEN__)
        if(!source.empty()){
            std::cerr<<"FAIL RT denoiser source retained\n";return 1;
        }
#else
        if(source.size()<1000){
            std::cerr<<"FAIL native RT denoiser source missing\n";return 1;
        }
#endif
    }
#if defined(__EMSCRIPTEN__)
    if(!materialGlsl.empty()||!materialMsl.empty()){
        std::cerr<<"FAIL hardware material query generated on Web\n";return 1;
    }
#else
    if(materialGlsl.find("rayQueryEXT")==std::string::npos||
       materialMsl.find("metal_raytracing")==std::string::npos){
        std::cerr<<"FAIL native hardware material query source missing\n";return 1;
    }
#endif
    namespace volume=aiverse::spectra::volume;
    namespace volumeRender=aiverse::spectra::volume::render_shaders;
    const std::string* volumeSources[]={
        &volume::shaders::kMetalSource,&volume::shaders::kGLSLSource,
        &volumeRender::kMetalSource,&volumeRender::kGLSLSource,
        &volumeRender::kFunctionalMetalSource,&volumeRender::kFunctionalGLSLSource,
        &volumeRender::kBatchMetalSource,&volumeRender::kBatchGLSLSource,
        &volumeRender::kHybridMetalSource,&volumeRender::kHybridGLSLSource
    };
    for(const auto* source:volumeSources){
#if defined(__EMSCRIPTEN__)
        if(!source->empty()){
            std::cerr<<"FAIL SpectraFX compute volume source retained\n";return 1;
        }
#else
        if(source->size()<1000){
            std::cerr<<"FAIL SpectraFX compute volume source missing\n";return 1;
        }
#endif
    }
#if defined(__EMSCRIPTEN__)
    if(!volumeRender::functionalVariant("unused",false,true).empty()){
        std::cerr<<"FAIL SpectraFX Web volume variant generated\n";return 1;
    }
#endif
    if(std::string_view(aiverse::spectra::shaders::kProceduralBillboardGLSLVertex).empty()||
       std::string_view(aiverse::spectra::shaders::kProceduralBillboardGLSLFragment).empty()||
       std::string_view(aiverse::spectra::volumetric_particles::vertex).empty()||
       std::string_view(aiverse::spectra::volumetric_particles::fragment).empty()){
        std::cerr<<"FAIL portable SpectraFX raster shader missing\n";return 1;
    }
    const auto rtGlsl=rtrefl::glslKernel(32),rtMetal=rtrefl::mslKernel(32);
#if defined(__EMSCRIPTEN__)
    if(!rtGlsl.empty()||!rtMetal.empty()||!rtrefl::glslKernelCommon(32).empty()||
       !rtrefl::rtHitLightingGlsl().empty()||!rtrefl::rtLumaGlsl().empty()||
       !rtrefl::rtLumaMsl().empty()){
        std::cerr<<"FAIL native ray query source retained\n";return 1;
    }
#else
    if(rtGlsl.find("rayQueryEXT")==std::string::npos||
       rtMetal.find("metal_raytracing")==std::string::npos||
       rtrefl::glslKernelCommon(32).empty()){
        std::cerr<<"FAIL native ray query source missing\n";return 1;
    }
#endif
    const std::string vs=shaders::kModelVS,fs=shaders::kModelFS,
        sv=shaders::kModelShadowVS,sf=shaders::kModelShadowFS;
    if(!unique(vs,"    // SG_VERTEX\n")||!unique(sv,"    // SG_VERTEX\n")||
       !unique(fs,"    // SG_COLOR\n")||!unique(sf,"    // SG_COLOR\n")||
       !unique(fs,"    // SG_SURFACE\n")||!unique(fs,"// Actor aperture:")||
       !unique(fs,"    } // lit material\n")) {
        std::cerr<<"FAIL source injection markers\n";return 1;
    }
    const auto& crystalMetal=aiverse::fx::gpu_render_shaders::kCrystalParticleMetal;
    const auto& crystalFragment=aiverse::fx::gpu_render_shaders::kCrystalParticleFS;
    if(crystalFragment.find("macroClipCrystalArm(")==std::string::npos){
        std::cerr<<"FAIL SpectraFX GLSL crystal kernel\n";return 1;
    }
#if defined(__EMSCRIPTEN__)
    if(!macro::kAnalyticMsl.empty()||!crystalMetal.empty()||
       !macro::particleOwnerKernel(true,true).empty()||
       !shaders::terrainAppearanceChartKernel(true).empty()||
       !shaders::terrainMacroAnalyticBody(true).empty()||
       !shaders::terrainMacroHeightMsl().empty()||
       !shaders::terrainMacroArrayAnchorMsl().empty()||
       !shaders::terrainMacroCompositeMsl().empty()){
        std::cerr<<"FAIL native MSL retained or generated\n";return 1;
    }
#else
    if(macro::kAnalyticMsl.size()<10000||crystalMetal.size()<1000||
       crystalMetal.find("macroClipCrystalArm(")==std::string::npos){
        std::cerr<<"FAIL native MSL missing\n";return 1;
    }
#endif
    auto v=vs,g=fs;
    if(!subsurface::injectGlslVertex(v)||!subsurface::injectGlsl(g)){
        std::cerr<<"FAIL Subsurface GLSL injection\n";return 1;
    }
    g=fs;
    if(!macro::injectAppearanceGlsl(g)){
        std::cerr<<"FAIL MACRO appearance GLSL injection\n";return 1;
    }
#if defined(__EMSCRIPTEN__)
    for(unsigned mode=1;mode<=4;++mode){
        g=fs;std::string metal="unchanged";
        const bool ok=mode==1?macro::injectAppearanceShaders(g,metal,true):
            mode==2?macro::injectAnalyticShaders(g,metal,true):
            mode==3?macro::injectHeightReliefShaders(g,metal,true):
                    macro::injectCompositeReliefShaders(g,metal,true);
        if(ok||g!=fs||metal!="unchanged"){
            std::cerr<<"FAIL unsupported MACRO Metal request\n";return 1;
        }
    }
    v=vs;g=fs;
    std::string particleMetal="unchanged";
    if(macro::injectParticleMix(v,g,particleMetal,1,0,0,0,0,true)||
       v!=vs||g!=fs||particleMetal!="unchanged"){
        std::cerr<<"FAIL unsupported particle Metal request\n";return 1;
    }
    g=fs;
    std::string unusedMetal="unchanged";
    if(macro::injectSlabTransmissionShaders(g,unusedMetal,true)||
       g!=fs||unusedMetal!="unchanged"){
        std::cerr<<"FAIL native-only slab request did not fail closed\n";return 1;
    }
#endif
    g=fs;
    if(!macro::injectSlabTransmissionGlsl(g)){
        std::cerr<<"FAIL MACRO slab GLSL injection\n";return 1;
    }
    g=fs;
    if(!gbuffer::injectModelGlsl(g)||!gbuffer::injectIndirectDiffuseGlsl(g,true)){
        std::cerr<<"FAIL GBuffer GLSL injection\n";return 1;
    }
    for(unsigned mode=2;mode<=4;++mode){
        g=fs;
        const bool ok=mode==2?macro::injectAnalyticGlsl(g):
                      mode==3?macro::injectHeightReliefGlsl(g):
                              macro::injectCompositeReliefGlsl(g);
        if(!ok){std::cerr<<"FAIL MACRO GLSL injection mode "<<mode<<'\n';return 1;}
    }
    if(!unique(macro::kAnalyticGlsl,"// Rotate the existing normal-map result")||
       !unique(macro::kHeightReliefGlsl,"// The full-resolution linear red channel represents signed metres:")){
        std::cerr<<"FAIL MACRO extraction anchors\n";return 1;
    }
    const auto particle=macro::particleOwnerKernel(false,true);
    if(particle.find("particleOwnerTraceGrains(")==std::string::npos||
       particle.find("particleOwnerTraceHeight(")==std::string::npos||
       particle.find("particleOwnerRotateNormal(")!=std::string::npos){
        std::cerr<<"FAIL MACRO particle owner extraction\n";return 1;
    }
    constexpr std::string_view ordinary="// A single opaque Unlit draw";
#if defined(__EMSCRIPTEN__) && !defined(AIVERSE_WEB_KEEP_SHADER_COMMENTS)
    if(fs.find(ordinary)!=std::string::npos){
#else
    if(fs.find(ordinary)==std::string::npos){
#endif
        std::cerr<<"FAIL comment storage mode\n";return 1;
    }
    const std::string appearance=macro::kAppearanceGlsl,analytic=macro::kAnalyticGlsl,
        relief=macro::kHeightReliefGlsl,composite=macro::kCompositeGlsl,crystal=macro::kCrystalGlsl;
    if(argc==2){
        const std::string root=argv[1];
        const std::string* sources[]={&vs,&fs,&sv,&sf,&appearance,&analytic,&relief,&composite,&crystal};
        const char* names[]={"vs","fs","shadow-vs","shadow-fs","appearance","analytic","relief","composite","crystal"};
        for(unsigned i=0;i<9;++i){
            std::ofstream out(root+"."+names[i],std::ios::binary);
            out.write(sources[i]->data(),static_cast<std::streamsize>(sources[i]->size()));
            if(!out)return 2;
        }
    }else if(argc!=1)return 2;
    std::cout<<"PASS model shader source storage GLSL="<<fs.size()<<'\n';
    return 0;
}
