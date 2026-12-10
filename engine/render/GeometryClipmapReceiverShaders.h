// Same material, normal and lattice as ordinary PBR; output only the
// existing LumaWeave receiver ABI. No analytic fragment depth or mesh owner.
#pragma once
#include "engine/render/GeometryClipmapMacroShaders.h"

namespace aiverse::render {
inline constexpr uint8_t kGeometryClipmapMaterialReceiver=1u;
inline constexpr uint8_t kGeometryClipmapSurfaceReceiver=2u;
inline constexpr uint8_t kGeometryClipmapReceivers=3u;
inline constexpr bool validGeometryClipmapReceivers(uint8_t mask) {
    return mask && !(mask&~kGeometryClipmapReceivers);
}
// Four independent source bits, then a receiver-kind bit.
inline constexpr size_t geometryClipmapReceiverIndex(bool surface,bool seam,bool vt,bool far,bool appearance) {
    return size_t(seam)+2u*size_t(far)+4u*size_t(appearance)+8u*size_t(vt)+16u*size_t(surface);
}

namespace shaders {
inline GeometryClipmapPbrShaderSource geometryClipmapReceiverShaderSource(
        bool surface,bool seam,bool vt,bool far,bool appearance) {
    auto s=appearance?geometryClipmapMacroShaderSource(seam,vt,far):
        far?geometryClipmapFarControlShaderSource(seam,vt,false):
        vt?geometryClipmapVirtualShaderSource(seam,false):geometryClipmapPbrShaderSource(seam);
    // Keep the canonical sampling and world-normal prefix. Replace only
    // lighting/fog/tone encoding. Terrain is dielectric (metallic=0).
    const auto replaceTail=[](std::string& src,const char* start,const char* end,const char* output) {
        const auto first=src.find(start);
        if(first==std::string::npos||src.find(start,first+1)!=std::string::npos)
            throw std::logic_error("Clipmap receiver lighting marker");
        const auto last=src.find(end,first);
        if(last==std::string::npos||src.find(end,last+1)!=std::string::npos)
            throw std::logic_error("Clipmap receiver output marker");
        src.replace(first,last-first+std::char_traits<char>::length(end),output);
    };
    replaceTail(s.fragment,"    vec3 L=terrainControlSafeNormal(u_sunDir.xyz)",
        "o_colour=vec4(rtsEncodeScene(rtsToneScene(col,u_skyColor.w>0.5)),1.0);",
        surface?"    o_colour=vec4(normal,clamp(s.roughness,0.045,1.0));":
                "    o_colour=vec4(max(s.base,vec3(0.0)),0.0);");
#if !defined(__EMSCRIPTEN__)
    replaceTail(s.metal,"    float3 L=terrainControlSafeNormal(f.sunDir.xyz)",
        "return float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);",
        surface?"    return float4(normal,clamp(s.roughness,0.045,1.0));":
                "    return float4(max(s.base,float3(0.0)),0.0);");
#endif
    return s;
}
} // namespace shaders
} // namespace aiverse::render
