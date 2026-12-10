// Checked displaced terrain receivers. Change only the final visible
// value of the canonical main MACRO shader: all hit, depth, pigment,
// texture and normal computations stay byte-identical.
#pragma once
#include "GeometryClipmapMacroGrainDetailShaders.h"

namespace aiverse::render {
inline constexpr size_t geometryClipmapMacroReceiverIndex(bool surface,bool transition,bool relief)noexcept{
    return size_t(transition)+2u*size_t(relief)+4u*size_t(surface);
}
namespace shaders {
inline GeometryClipmapPbrShaderSource geometryClipmapMacroReceiverShaderSource(
        bool surface,bool transition,bool relief){
    auto s=geometryClipmapMacroDetailShaderSource(transition,false,false,macro::TileModelPass::None,relief,false);
    // Keep gl_FragDepth and Metal [[depth(any)]]. Only change the output.
    terrainVirtualReplace(s.fragment,
        "o_colour=vec4(rtsEncodeScene(rtsToneScene(col,u_skyColor.w>0.5)),1.0);",
        surface?"o_colour=vec4(normal,clamp(s.roughness,0.045,1.0));":
                "o_colour=vec4(max(s.base,vec3(0.0)),0.0);");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "o.color=float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);",
        surface?"o.color=float4(normal,clamp(s.roughness,0.045,1.0));":
                "o.color=float4(max(s.base,float3(0.0)),0.0);");
#endif
    return s;
}
} // namespace shaders
} // namespace aiverse::render
