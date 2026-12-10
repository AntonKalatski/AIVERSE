// Final terrain-only analytical shader adapter. Preserve the canonical
// intersection and pigment kernels; change only the large-world chart
// transport and the existing PBR material's raw/chart colour handoff.
// Model MACRO shader sources and their ABI remain unchanged.
#pragma once
#include "engine/render/GeometryClipmapMacroResidualShaders.h"

namespace aiverse::render::shaders {

inline void terrainMacroSplitChartSource(GeometryClipmapPbrShaderSource& s,
        bool withRelief,bool residual,bool trace) {
    // All analytical terrain variants share the same 4096-byte U6.
    terrainVirtualReplace(s.fragment,
        "layout(std140) uniform U6 { TerrainMacroGrainSlot u_terrainGrains[32]; };",
        "struct TerrainMacroGrainChart { uvec2 cell; vec2 phase; };\n"
        "layout(std140) uniform U6 { TerrainMacroGrainSlot u_terrainGrains[32]; TerrainMacroGrainChart u_grainCharts[32]; };");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"struct TerrainMacroGrainU { TerrainMacroGrainSlot slots[32]; };",
        "struct TerrainMacroGrainChart { uint2 cell; float2 phase; };\n"
        "struct TerrainMacroGrainU { TerrainMacroGrainSlot slots[32]; TerrainMacroGrainChart charts[32]; };");
#endif
    if(residual)return; // existing continuous residual uses no grain hash
    const size_t kernels=withRelief?2:1;
    // Both standalone and height-anchored canonical grain bodies use
    // local chart coordinates and the integer origin cell separately.
    // The global cell is reconstructed in unsigned modulo arithmetic.
    terrainVirtualReplace(s.fragment,"vec4 shape,vec4 view\n",
        "vec4 shape,vec4 view,uvec2 originCell,vec2 originPhase\n",kernels);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"float4 shape,float4 view\n",
        "float4 shape,float4 view,uint2 originCell,float2 originPhase\n",kernels);
#endif
    terrainVirtualReplace(s.fragment,"vec2 lattice=(uv*metric.xy)/grain.x;",
        "vec2 lattice=(uv*metric.xy)/grain.x+originPhase;",kernels);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"float2 lattice=(uv*metric.xy)/grain.x;",
        "float2 lattice=(uv*metric.xy)/grain.x+originPhase;",kernels);
#endif
    terrainVirtualReplace(s.fragment,"ivec2 c=origin+ivec2(x,y);",
        "ivec2 c=ivec2(originCell+uvec2(origin+ivec2(x,y)));",kernels);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"int2 c=origin+int2(x,y);",
        "int2 c=as_type<int2>(originCell+as_type<uint2>(origin+int2(x,y)));",kernels);
#endif
    // Precision admission depends on actual local raster position rather
    // than distance to the fixed (potentially remote) material anchor.
    terrainVirtualReplace(s.fragment,"vec2 chart=p+u_macroChartOffset.xy;","vec2 chart=p;");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"float2 chart=p+chartOffset;","float2 chart=p;");
#endif
    terrainVirtualReplace(s.fragment,
        "float chartError=max(max(abs(p.x),abs(p.y)),\n"
        "        max(abs(u_macroChartOffset.x),abs(u_macroChartOffset.y)))*0.0000002384185791015625;",
        "float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625;",kernels);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "float chartError=max(max(abs(p.x),abs(p.y)),\n"
        "        max(abs(chartOffset.x),abs(chartOffset.y)))*0.0000002384185791015625f;",
        "float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625f;");
    if(withRelief)terrainVirtualReplace(s.metal,
        "float chartError=max(max(abs(p.x),abs(p.y)),max(abs(chartOffset.x),abs(chartOffset.y)))*0.0000002384185791015625f;",
        "float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625f;");
#endif
    // The canonical kernel's local cell/footprint bounds remain in force.
    // Do not certify a hit whose geometric offset is lost to float position
    // rounding (even if the integer material cell is stable).
    terrainVirtualReplace(s.fragment,"vec3 hitPosition=position+offset;",
        "vec3 hitPosition=position+offset;\n"
        "    if(dot(hitPosition-position,hitPosition-position)<=0.0)return result;",
        kernels);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"float3 hitPosition=position+offset;",
        "float3 hitPosition=position+offset;\n"
        "    if(dot(hitPosition-position,hitPosition-position)<=0.0f)return result;",
        kernels);
#endif
    if(!trace)return;
    terrainVirtualReplace(s.fragment,
        "macroTraceGrains(v_position,macroGeom,p+u_macroChartOffset.xy,px,py,dx,dy,",
        "macroTraceGrains(v_position,macroGeom,p,px,py,dx,dy,");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "macroTraceGrains(in.world,macroGeom,p+macroTerrain.chartOffset.xy,px,py,dx,dy,",
        "macroTraceGrains(in.world,macroGeom,p,px,py,dx,dy,");
#endif
    terrainVirtualReplace(s.fragment,"mg.grain,mg.shape,mg.view);",
        "mg.grain,mg.shape,mg.view,u_grainCharts[int(macroSlot)].cell,u_grainCharts[int(macroSlot)].phase);");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"mg.grain,mg.shape,mg.view);",
        "mg.grain,mg.shape,mg.view,macroGrains.charts[macroSlot].cell,macroGrains.charts[macroSlot].phase);");
#endif
    if(withRelief){
        terrainVirtualReplace(s.fragment,
            "terrainMacroTraceAnchoredGrains(v_position,macroGeom,p+u_macroChartOffset.xy,px,py,dx,dy,",
            "terrainMacroTraceAnchoredGrains(v_position,macroGeom,p,px,py,dx,dy,");
#if !defined(__EMSCRIPTEN__)
        terrainVirtualReplace(s.metal,
            "terrainMacroTraceAnchoredGrains(in.world,macroGeom,p+macroTerrain.chartOffset.xy,px,py,dx,dy,",
            "terrainMacroTraceAnchoredGrains(in.world,macroGeom,p,px,py,dx,dy,");
#endif
        terrainVirtualReplace(s.fragment,"mg.grain,mg.shape,mg.view,tex14,",
            "mg.grain,mg.shape,mg.view,u_grainCharts[int(macroSlot)].cell,u_grainCharts[int(macroSlot)].phase,tex14,");
#if !defined(__EMSCRIPTEN__)
        terrainVirtualReplace(s.metal,"mg.grain,mg.shape,mg.view,tex14,",
            "mg.grain,mg.shape,mg.view,macroGrains.charts[macroSlot].cell,macroGrains.charts[macroSlot].phase,tex14,");
#endif
    }
}

// Use the existing chart-colour result as the chart branch of the
// canonical grain pigment kernel, and the original PBR base as its raw
// branch. Do NOT refine the already refined colour a second time.
// Composite U6 detail fields are occupied by height metadata: U5 owns
// the authored appearance controls; the stable grain seed comes from U6.
inline void terrainMacroGrainPigmentSource(GeometryClipmapPbrShaderSource& s) {
    terrainVirtualReplace(s.fragment,
        "vec3 macroGrainAlbedo(vec3 base,MacroRayHit hit,vec2 du,vec2 dv,\n"
        "    vec4 metric,vec4 detail,uvec4 keys,vec4 pigment) {\n"
        "    vec3 chart=macroRefineAlbedo(base,hit.uv,du,dv,metric,detail,keys);",
        "vec3 terrainMacroGrainAlbedo(vec3 chart,vec3 base,MacroRayHit hit,\n"
        "    vec4 metric,vec4 detail,uvec4 keys,vec4 pigment) {");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "float3 macroGrainAlbedo(float3 base,MacroRayHit hit,float2 du,float2 dv,\n"
        "    float4 metric,float4 detail,uint4 keys,float4 pigment) {\n"
        "    float3 chart=macroRefineAlbedo(base,hit.uv,du,dv,metric,detail,keys);",
        "float3 terrainMacroGrainAlbedo(float3 chart,float3 base,MacroRayHit hit,\n"
        "    float4 metric,float4 detail,uint4 keys,float4 pigment) {");
#endif
    terrainVirtualReplace(s.fragment,
        "clipmapMaterial(uint slot,TerrainControlDecoded c,vec2 p,vec2 dx,vec2 dy) {",
        "clipmapMaterial(uint slot,TerrainControlDecoded c,vec2 p,vec2 dx,vec2 dy,out vec3 macroRawBase) {");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "clipmapMaterial(constant U2& u,uint slot,TerrainControlDecoded c,constant TerrainMacroU& macroTerrain,",
        "clipmapMaterial(constant U2& u,uint slot,TerrainControlDecoded c,constant TerrainMacroU& macroTerrain,thread float3& macroRawBase,");
#endif
    terrainVirtualReplace(s.fragment,"clipmapMaterial(c.baseSlot,c,p,dx,dy)","clipmapMaterial(c.baseSlot,c,p,dx,dy,macroRawBase)");
    terrainVirtualReplace(s.fragment,"clipmapMaterial(c.overlaySlot,c,p,dx,dy)","clipmapMaterial(c.overlaySlot,c,p,dx,dy,macroRawBase)",2);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"clipmapMaterial(u,c.baseSlot,c,macroTerrain,","clipmapMaterial(u,c.baseSlot,c,macroTerrain,macroRawBase,");
    terrainVirtualReplace(s.metal,"clipmapMaterial(u,c.overlaySlot,c,macroTerrain,","clipmapMaterial(u,c.overlaySlot,c,macroTerrain,macroRawBase,",2);
#endif
    // Capture before the existing chart refinement, including the same
    // far blend. A grain is only admitted for a single effective slot.
    terrainVirtualReplace(s.fragment,"        s.base=macroRefineAlbedo(s.base,",
        "        macroRawBase=s.base;\n        s.base=macroRefineAlbedo(s.base,");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"        s.base=macroRefineAlbedo(s.base,",
        "        macroRawBase=s.base;\n        s.base=macroRefineAlbedo(s.base,");
#endif
    terrainVirtualReplace(s.fragment,"    if(farWeight>=1.0)return farSurface;",
        "    if(farWeight>=1.0){macroRawBase=farSurface.base;return farSurface;}\n"
        "    macroRawBase=mix(macroRawBase,farSurface.base,farWeight);");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"    if(farWeight>=1.0)return farSurface;",
        "    if(farWeight>=1.0){macroRawBase=farSurface.base;return farSurface;}\n"
        "    macroRawBase=mix(macroRawBase,farSurface.base,farWeight);");
#endif
    terrainVirtualReplace(s.fragment,"    bool macroTerrainHit=false;",
        "    bool macroTerrainHit=false,terrainPigmentValid=false;\n    MacroRayHit terrainPigmentHit;");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"    bool macroTerrainHit=false;",
        "    bool macroTerrainHit=false,terrainPigmentValid=false;\n    MacroRayHit terrainPigmentHit;");
#endif
    terrainVirtualReplace(s.fragment,"        if(macroTerrainHit) {",
        "        if(macroTerrainHit) {\n            terrainPigmentHit=hit;terrainPigmentValid=hit.grainHit;");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"        if(macroTerrainHit) {",
        "        if(macroTerrainHit) {\n            terrainPigmentHit=hit;terrainPigmentValid=hit.grainHit;");
#endif
    terrainVirtualReplace(s.fragment,"    TerrainControlSurface s;\n    if(c.weight>=1.0)",
        "    vec3 macroRawBase=vec3(0.0);\n    TerrainControlSurface s;\n    if(c.weight>=1.0)");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"    TerrainControlSurface s;\n    if(c.weight>=1.0)",
        "    float3 macroRawBase=float3(0.0f);\n    TerrainControlSurface s;\n    if(c.weight>=1.0)");
#endif
    terrainVirtualReplace(s.fragment,"    vec3 g=terrainControlSafeNormal(cross(px,py));",
        "    if(terrainPigmentValid){\n"
        "        TerrainMacroSlot pigmentProfile=u_macroSlots[int(macroSlot)];\n"
        "        uvec4 pigmentKeys=pigmentProfile.keys;pigmentKeys.x=mg.keys.x;\n"
        "        s.base=terrainMacroGrainAlbedo(s.base,macroRawBase,terrainPigmentHit,\n"
        "            pigmentProfile.metric,pigmentProfile.detail,pigmentKeys,mg.pigment);\n"
        "    }\n    vec3 g=terrainControlSafeNormal(cross(px,py));");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"    float3 g=terrainControlSafeNormal(cross(px,py));",
        "    if(terrainPigmentValid){\n"
        "        MacroAppearanceU pigmentProfile=macroTerrain.slots[macroSlot];\n"
        "        uint4 pigmentKeys=pigmentProfile.keys;pigmentKeys.x=mg.keys.x;\n"
        "        s.base=terrainMacroGrainAlbedo(s.base,macroRawBase,terrainPigmentHit,\n"
        "            pigmentProfile.metric,pigmentProfile.detail,pigmentKeys,mg.pigment);\n"
        "    }\n    float3 g=terrainControlSafeNormal(cross(px,py));");
#endif
}

// Only this final source is handed to the native analytical terrain
// pipelines. The lower-level source builders remain composable and their
// existing exact anchors are not changed by the terrain-specific adapter.
inline GeometryClipmapPbrShaderSource geometryClipmapMacroDetailShaderSource(
        bool transition,bool vt,bool far,macro::TileModelPass phase,bool withRelief,bool residual) {
    if(residual&&(!withRelief||transition))throw std::logic_error("Terrain residual detail route");
    auto s=residual?geometryClipmapMacroResidualShaderSource(transition,vt,far,phase):
        withRelief?geometryClipmapMacroReliefShaderSource(transition,vt,far,phase):
                   geometryClipmapMacroGrainShaderSource(transition,vt,far,phase);
    const bool trace=phase!=macro::TileModelPass::Base;
    terrainMacroSplitChartSource(s,withRelief,residual,trace);
    // Native centre publishes only depth/owner metadata, not visible RGB.
    // Base and residual phases preserve their existing material path.
    if(!residual&&trace&&phase!=macro::TileModelPass::NativeCentre)
        terrainMacroGrainPigmentSource(s);
    return s;
}
} // namespace aiverse::render::shaders
