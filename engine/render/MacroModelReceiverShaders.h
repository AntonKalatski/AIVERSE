// Reuse the canonical ModelDraw MACRO hit/material/depth path. The
// existing Luma receiver outputs are relocated after shared specular AA,
// so roughness is the same one actually consumed by the HDR colour pass.
#pragma once
#include "MacroCompositeShaders.h"

namespace aiverse::render::macro {
inline bool deferMacroModelReceiverOutputs(std::string& glsl,std::string& msl,bool buildMsl){
    const auto move=[](std::string& src)->bool{
        constexpr std::string_view surface="#if defined(LUMAWEAVE_SURFACE)";
        constexpr std::string_view material="#if defined(LUMAWEAVE_MATERIAL)";
        constexpr std::string_view end="#endif\n";
        constexpr std::string_view finish="    metallic = clamp(metallic, 0.0, 1.0);\n";
        const auto first=src.find(surface),second=src.find(material);
        if(first==std::string::npos||second==std::string::npos||second<=first||
           src.find(surface,first+surface.size())!=std::string::npos||
           src.find(material,second+material.size())!=std::string::npos)return false;
        const auto last=src.find(end,second);
        const auto after=src.find(finish,last);
        if(last==std::string::npos||after==std::string::npos||
           src.find(finish,after+finish.size())!=std::string::npos)return false;
        const size_t count=last+end.size()-first;
        auto outputs=src.substr(first,count);
        src.erase(first,count);
        src.insert(after-count+finish.size(),outputs);
        return true;
    };
    auto g=glsl;std::string m;
    if(buildMsl)m=msl;
    if(!move(g)||(buildMsl&&!move(m)))return false;
    glsl.swap(g);if(buildMsl)msl.swap(m);return true;
}
inline bool deferMacroModelReceiverOutputs(std::string& glsl,std::string& msl){
    return deferMacroModelReceiverOutputs(glsl,msl,true);
}
inline bool injectCheckedMacroModelReceiverShaders(std::string& glsl,std::string& msl,uint8_t mode,bool buildMsl){
    auto g=glsl;std::string m;
    if(buildMsl)m=msl;
    if(!deferMacroModelReceiverOutputs(g,m,buildMsl))return false;
    const bool ok=mode==2?injectAnalyticShaders(g,m,buildMsl):
                  mode==3?injectHeightReliefShaders(g,m,buildMsl):
                  mode==4?injectCompositeReliefShaders(g,m,buildMsl):false;
    if(!ok)return false;
    glsl.swap(g);if(buildMsl)msl.swap(m);return true;
}
inline bool injectCheckedMacroModelReceiverShaders(std::string& glsl,std::string& msl,uint8_t mode){
    return injectCheckedMacroModelReceiverShaders(glsl,msl,mode,true);
}
} // namespace aiverse::render::macro
