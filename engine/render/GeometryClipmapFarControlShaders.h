// Nearest categorical far-control lookup for all existing clipmap
// material permutations. No filtered sample of packed material IDs.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapVirtualShaders.h"

namespace aiverse::render::shaders {
inline constexpr const char* kTerrainFarControlGLSL=R"GLSL(
layout(std140) uniform U4 {
    ivec4 u_farWindows[24];
    ivec4 u_farRange;
};
uint terrainControlReadFar(highp sampler2D nearMap,highp sampler2D farMap,
        ivec2 cell,ivec2 origin,int side,uint outsideWord) {
    ivec2 delta=cell-origin;
    if(all(greaterThanEqual(delta,ivec2(0)))&&all(lessThan(delta,ivec2(side))))
        return terrainControlRead(nearMap,cell,origin,side,outsideWord);
    if(any(lessThan(cell,ivec2(u_farRange.y)))||any(greaterThan(cell,ivec2(u_farRange.z))))
        return outsideWord;
    for(int i=0;i<24;++i) {
        if(i>=u_farRange.x)break;
        ivec4 w=u_farWindows[i];
        ivec2 coarse=terrainControlCellFloorDiv(cell,w.z);
        ivec2 page=terrainControlCellFloorDiv(coarse,32);
        ivec2 rel=page-w.xy;
        if(any(lessThan(rel,ivec2(0)))||any(greaterThanEqual(rel,ivec2(4))))continue;
        ivec2 texel=terrainControlCellMod(page,4)*32+terrainControlCellMod(coarse,32)+ivec2(0,w.w);
        return terrainControlWord(texelFetch(farMap,texel,0));
    }
    return outsideWord;
}
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainFarControlMSL="";
#else
inline constexpr const char* kTerrainFarControlMSL=R"MSL(
struct U4 {
    int4 farWindows[24];
    int4 farRange;
};
static uint terrainControlReadFar(texture2d<float,access::read> nearMap,
        texture2d<float,access::read> farMap,int2 cell,int2 origin,int side,uint outsideWord,
        constant U4& farControl) {
    int2 delta=cell-origin;
    if(all(delta>=int2(0))&&all(delta<int2(side)))
        return terrainControlRead(nearMap,cell,origin,side,outsideWord);
    if(any(cell<int2(farControl.farRange.y))||any(cell>int2(farControl.farRange.z)))
        return outsideWord;
    for(int i=0;i<24;++i) {
        if(i>=farControl.farRange.x)break;
        int4 w=farControl.farWindows[i];
        int2 coarse=terrainControlCellFloorDiv(cell,w.z);
        int2 page=terrainControlCellFloorDiv(coarse,32);
        int2 rel=page-w.xy;
        if(any(rel<int2(0))||any(rel>=int2(4)))continue;
        int2 texel=terrainControlCellMod(page,4)*32+terrainControlCellMod(coarse,32)+int2(0,w.w);
        return terrainControlWord(farMap.read(uint2(texel),0));
    }
    return outsideWord;
}
)MSL";
#endif

// Direct PBR and feedback use slot 7; virtual color uses slot 13, after
// the six canonical VT atlas/table slots. U4 is shared in every variant.
inline GeometryClipmapPbrShaderSource geometryClipmapFarControlShaderSource(
        bool transition,bool virtualColor=false,bool feedback=false) {
    auto s=(virtualColor||feedback)?geometryClipmapVirtualShaderSource(transition,feedback):
                                  geometryClipmapPbrShaderSource(transition);
    const int slot=virtualColor&&!feedback?13:7;
    const auto name="tex"+std::to_string(slot);
    terrainVirtualReplace(s.fragment,"void main() {",
        std::string(kTerrainFarControlGLSL)+"uniform highp sampler2D "+name+";\nvoid main() {");
    terrainVirtualReplace(s.fragment,
        "terrainControlRead(tex2,cell,u_control.xy,u_control.z,u_flags.x)",
        "terrainControlReadFar(tex2,"+name+",cell,u_control.xy,u_control.z,u_flags.x)");
#if !defined(__EMSCRIPTEN__)
    const std::string entry="fragment float4 fs_main(VOut in [[stage_in]],";
    terrainVirtualReplace(s.metal,entry,std::string(kTerrainFarControlMSL)+entry+
        "constant U4& farControl [[buffer(5)]],texture2d<float,access::read> "+
        name+" [[texture("+std::to_string(slot)+")]],");
    terrainVirtualReplace(s.metal,
        "terrainControlRead(tex2,cell,u.control.xy,u.control.z,u.flags.x)",
        "terrainControlReadFar(tex2,"+name+",cell,u.control.xy,u.control.z,u.flags.x,farControl)");
#endif
    return s;
}
} // namespace aiverse::render::shaders
