// Host-only shader source factory acceptance; no GPU or driver required.
#include "engine/render/GeometryClipmapMacroReceiverShaders.h"
#include "engine/render/GeometryClipmapReceiverShaders.h"
#include "engine/render/GeometryClipmapLocalLightingShaders.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace aiverse::render;
// The source stubs are deliberately non-null and independent of comment opt-out.
constexpr const char* kTerrainNativeOnlySources[]={
    shaders::kTerrainFarControlMSL,
    shaders::kGeometryClipmapMSL,
    shaders::kGeometryClipmapTransitionMSL,
    shaders::kTerrainMacroCombinedReliefMSL,
    shaders::kTerrainMacroCompositeSlotsMSL,
    shaders::kTerrainMacroGrainMSL,
    shaders::kTerrainMacroReliefGuardMSL,
    shaders::kTerrainMacroResidualMSL,
    shaders::kGeometryClipmapPbrFragmentMSL,
    shaders::kTerrainVirtualUniformMSL,
    shaders::kTerrainVirtualTapMSL,
    shaders::kTerrainVirtualColorMSL,
    shaders::kTerrainVirtualFeedbackMSL
};
constexpr bool terrainNativeStorageContract(){
    for(const auto* source:kTerrainNativeOnlySources){
#if defined(__EMSCRIPTEN__)
        if(!source||source[0]!='\0')return false;
#else
        if(!source||std::string_view(source).size()<100)return false;
#endif
    }
    return true;
}
static_assert(terrainNativeStorageContract());
int main(int argc,char** argv){
    if(argc!=2)return 2;
    std::ofstream out(argv[1],std::ios::binary);
    if(!out)return 2;
    unsigned count=0;
    const auto check=[&](const shaders::GeometryClipmapPbrShaderSource& s){
        if(s.vertex.empty()||s.fragment.empty())throw std::logic_error("empty GLSL");
#if defined(__EMSCRIPTEN__)
        if(!s.metal.empty())throw std::logic_error("Web generated MSL");
#else
        if(s.metal.empty())throw std::logic_error("native missing MSL");
#endif
        // Explicit length framing makes byte parity independent of shader content.
        out<<s.vertex.size()<<'\n'<<s.vertex<<s.fragment.size()<<'\n'<<s.fragment;
#if !defined(__EMSCRIPTEN__)
        if(!std::getenv("AIVERSE_TERRAIN_GLSL_ONLY"))out<<s.metal.size()<<'\n'<<s.metal;
#endif
        ++count;
    };
    using Phase=macro::TileModelPass;
    try{
#if defined(__EMSCRIPTEN__)
        if(!shaders::terrainMacroResidualSourceMsl().empty())
            throw std::logic_error("Web generated residual MSL");
#endif
        for(bool seam:{false,true}){
            check(shaders::geometryClipmapPbrShaderSource(seam));
            for(bool feedback:{false,true}){
                check(shaders::geometryClipmapVirtualShaderSource(seam,feedback));
                for(bool vt:{false,true})
                    check(shaders::geometryClipmapFarControlShaderSource(seam,vt,feedback));
            }
            for(bool vt:{false,true})for(bool far:{false,true}){
                check(shaders::geometryClipmapMacroShaderSource(seam,vt,far));
                for(bool appearance:{false,true}){
                    check(shaders::geometryClipmapLocalLightShaderSource(seam,vt,far,appearance));
                    for(bool surface:{false,true})
                        check(shaders::geometryClipmapReceiverShaderSource(surface,seam,vt,far,appearance));
                    for(bool native:{false,true})
                        check(shaders::geometryClipmapMacroReplayShaderSource(seam,vt,far,appearance,native));
                }
                for(Phase phase:{Phase::None,Phase::NativeCentre,Phase::Base,Phase::Candidate}){
                    check(shaders::geometryClipmapMacroGrainShaderSource(seam,vt,far,phase));
                    check(shaders::geometryClipmapMacroReliefShaderSource(seam,vt,far,phase));
                    if(!seam)check(shaders::geometryClipmapMacroResidualShaderSource(seam,vt,far,phase));
                    for(bool relief:{false,true})for(bool residual:{false,true}){
                        if(residual&&(!relief||seam))continue;
                        check(shaders::geometryClipmapMacroDetailShaderSource(seam,vt,far,phase,relief,residual));
                    }
                }
            }
            for(bool surface:{false,true})for(bool relief:{false,true})
                check(shaders::geometryClipmapMacroReceiverShaderSource(surface,seam,relief));
        }
    }catch(const std::exception& e){std::cerr<<"FAIL terrain source variant "<<count<<": "<<e.what()<<'\n';return 1;}
    if(!out)return 2;
    std::cout<<"PASS terrain shader factories: "<<count<<" variants\n";
    return 0;
}
