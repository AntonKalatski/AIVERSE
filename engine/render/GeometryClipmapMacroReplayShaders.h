// Exact existing PBR occluder replay for the canonical MACRO tile passes.
// This permutation does NOT advertise an analytic hit or replace terrain
// depth. It preserves every ordinary terrain occluder in the replay.
#pragma once
#include "engine/render/GeometryClipmapMacroShaders.h"
#include "engine/render/MacroTileModelShaders.h"

namespace aiverse::render::shaders {
inline GeometryClipmapPbrShaderSource geometryClipmapMacroReplayShaderSource(
        bool transition,bool virtualColor,bool far,bool appearance,bool nativeCentre) {
    auto s=appearance?geometryClipmapMacroShaderSource(transition,virtualColor,far):
        far?geometryClipmapFarControlShaderSource(transition,virtualColor,false):
        virtualColor?geometryClipmapVirtualShaderSource(transition,false):
                     geometryClipmapPbrShaderSource(transition);
    const std::string block=
        "layout(std140) uniform U7 { vec4 macroTileCrop; vec4 macroTileScreen; vec4 macroTileOwner; };\n";
    s.vertex.insert(0,block);s.fragment.insert(0,block);
    terrainVirtualReplace(s.vertex,"gl_Position=u_vp*vec4(v_position,1.0);",
        "gl_Position=u_vp*vec4(v_position,1.0);\n"
        "    gl_Position.xy=gl_Position.xy*macroTileCrop.xy+gl_Position.w*macroTileCrop.zw;");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"struct VOut {",
        "struct MacroTileU { float4 crop,screen,owner; };\nstruct VOut {");
    terrainVirtualReplace(s.metal,"vertex VOut vs_main(VIn in [[stage_in]],",
        "vertex VOut vs_main(VIn in [[stage_in]],constant MacroTileU& macroTile [[buffer(8)]],");
    terrainVirtualReplace(s.metal,"o.position=u.vp*float4(o.world,1.0);",
        "o.position=u.vp*float4(o.world,1.0);\n"
        "    o.position.xy=o.position.xy*macroTile.crop.xy+o.position.w*macroTile.crop.zw;");
#endif
    // Shadow PCF must use original physical pixel coordinates, not the
    // local scratch target pixel. Derivatives intentionally use the actual
    // raster density. Preserve original clip z/w and all PBR inputs.
    macro::replaceTileModelAll(s.fragment,"gl_FragCoord.xy",
        "(macroTileScreen.xy+gl_FragCoord.xy*macroTileScreen.z)");
#if !defined(__EMSCRIPTEN__)
    macro::replaceTileModelAll(s.metal,"in.position.xy",
        "(macroTile.screen.xy+in.position.xy*macroTile.screen.z)");
#endif
    terrainVirtualReplace(s.fragment,"layout(location=0) out vec4 o_colour;",
        nativeCentre?"vec4 o_colour;\nlayout(location=0) out vec4 macroTileMetadata;":
        "layout(location=0) out vec4 o_colour;\nlayout(location=1) out vec4 macroTileMetadata;");
    const std::string colour="o_colour=vec4(rtsEncodeScene(rtsToneScene(col,u_skyColor.w>0.5)),1.0);";
    terrainVirtualReplace(s.fragment,colour,colour+
        "\n    macroTileMetadata=vec4(gl_FragCoord.z,macroTileOwner.xy,macroTileOwner.w);");
#if !defined(__EMSCRIPTEN__)
    const std::string entry="fragment float4 fs_main(VOut in [[stage_in]],";
    if(nativeCentre) {
        terrainVirtualReplace(s.metal,entry,entry+"constant MacroTileU& macroTile [[buffer(8)]],");
        terrainVirtualReplace(s.metal,"return float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);",
            "return float4(in.position.z,macroTile.owner.xy,macroTile.owner.w);");
    }else {
        terrainVirtualReplace(s.metal,entry,
            "struct TerrainMacroTileOut { float4 color [[color(0)]]; float4 metadata [[color(1)]]; };\n"
            "fragment TerrainMacroTileOut fs_main(VOut in [[stage_in]],constant MacroTileU& macroTile [[buffer(8)]],");
        terrainVirtualReplace(s.metal,"return float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);",
            "TerrainMacroTileOut o;\n"
            "    o.color=float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);\n"
            "    o.metadata=float4(in.position.z,macroTile.owner.xy,macroTile.owner.w);return o;");
    }
#endif
    // owner.z stays 0: ordinary source, never terrain analytic eligibility.
    // owner.w is 1 for native/base, 0 for candidate (occluder depth only).
    return s;
}
} // namespace aiverse::render::shaders
