// Terrain adapter for MACRO's canonical anchored grain union. The grain
// lattice is fixed world X/Z; the height chart uses the actual terrain UV
// phase. Never hash a wrapped texture UV or a screen site for grain identity.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapMacroGrainShaders.h"
#include "engine/render/MacroCompositeShaders.h"

namespace aiverse::render::shaders {
inline std::string terrainMacroCanonicalCompositeBody(std::string_view source) {
    std::string s(source);
    const auto start=s.find("MacroRayHit macroTraceGrains(");
    const auto end=s.find("// Rotate the existing normal-map result",start);
    if(start==std::string::npos||end==std::string::npos)
        throw std::logic_error("MACRO canonical composite body");
    s=s.substr(start,end-start);
    terrainVirtualReplace(s,"#if defined(AIVERSE_MACRO_COMPOSITE)\n","",10);
    terrainVirtualReplace(s,"#endif\n","",10);
    terrainVirtualReplace(s,"MacroRayHit macroTraceGrains(","MacroRayHit terrainMacroTraceAnchoredGrains(");
    return s;
}
// Both anchored grains and displaced-base residual reuse this exact
// periodic signed-height anchor sampler. No second decoder or filter.
inline std::string terrainMacroArrayAnchorGlsl() {
    std::string anchor=macro::kCompositeGlsl;
    const auto end=anchor.find("MacroRayHit macroTraceComposite(");
    if(end==std::string::npos)throw std::logic_error("MACRO canonical anchor");
    anchor.resize(end);
    const auto filtered=anchor.find("    if(encoding<0.5");
    const auto periodic=anchor.find("    }",filtered);
    if(filtered==anchor.npos||periodic==anchor.npos)throw std::logic_error("Terrain RG16 anchor");
    anchor.erase(filtered,periodic+5-filtered);
    terrainVirtualReplace(anchor,"macroAnchorHeight(highp sampler2D heightTex,",
        "terrainMacroAnchorHeight(highp sampler2DArray heightTex,int layer,");
    terrainVirtualReplace(anchor,"macroHeightTexel(heightTex,cell","macroHeightTexel(heightTex,layer,cell",4);
    return anchor;
}
inline std::string terrainMacroCompositeGlsl() {
    auto anchor=terrainMacroArrayAnchorGlsl();
    auto s=terrainMacroCanonicalCompositeBody(terrainMacroAnalyticBody(false));
    terrainVirtualReplace(s,",highp sampler2D heightTex,MacroRayHit substrate",
        ",highp sampler2DArray heightTex,int layer,ivec2 heightSize,vec2 baseHeightUv,"
        "vec2 heightDx,vec2 heightDy,vec2 heightMetric,vec4 heightRows,MacroRayHit substrate");
    terrainVirtualReplace(s,"ivec2 heightSize=textureSize(heightTex,0);",
        "ivec3 atlasSize=textureSize(heightTex,0);\n"
        "    if(layer<0||layer>=atlasSize.z||any(greaterThan(heightSize,atlasSize.xy)))return result;");
    terrainVirtualReplace(s,"vec2 heightLattice=uv*vec2(heightSize);","vec2 heightLattice=baseHeightUv*vec2(heightSize);");
    terrainVirtualReplace(s,"vec2 pitchInv=vec2(heightSize)/metric.xy;","vec2 pitchInv=vec2(heightSize)/heightMetric;");
    terrainVirtualReplace(s,
        "float chartFp=max(max(length(mx),length(my)),\n"
        "        max(abs(uv.x*metric.x),abs(uv.y*metric.y))*0.0000002384185791015625);",
        "float chartFp=max(max(length(heightDx*heightMetric),length(heightDy*heightMetric)),\n"
        "        max(abs(baseHeightUv.x*heightMetric.x),abs(baseHeightUv.y*heightMetric.y))*0.0000002384185791015625);");
    terrainVirtualReplace(s,"vec2 centreUv=(vec2(c)+jitter)*grain.x/metric.xy;",
        "vec2 centreWorld=(U*centre.x+V*centre.y).xz*grain.x;\n"
        "            vec2 centreUv=baseHeightUv+vec2(dot(heightRows.xy,centreWorld),dot(heightRows.zw,centreWorld));");
    terrainVirtualReplace(s,"macroAnchorHeight(heightTex,centreUv,heightSize,shape.w,height)",
        "terrainMacroAnchorHeight(heightTex,layer,centreUv,heightSize,shape.w,height)");
    return anchor+s;
}
inline std::string terrainMacroArrayAnchorMsl() {
#if defined(__EMSCRIPTEN__)
    return {};
#endif
    std::string anchor=macro::kCompositeMsl;
    const auto end=anchor.find("MacroRayHit macroTraceComposite(");
    if(end==std::string::npos)throw std::logic_error("MACRO canonical anchor");
    anchor.resize(end);
    const auto filtered=anchor.find("    if(encoding<0.5");
    const auto periodic=anchor.find("    }",filtered);
    if(filtered==anchor.npos||periodic==anchor.npos)throw std::logic_error("Terrain RG16 anchor");
    anchor.erase(filtered,periodic+5-filtered);
    terrainVirtualReplace(anchor,"macroAnchorHeight(texture2d<float> heightTex,",
        "terrainMacroAnchorHeight(texture2d_array<float,access::read> heightTex,uint layer,");
    terrainVirtualReplace(anchor,"macroHeightTexel(heightTex,cell","macroHeightTexel(heightTex,layer,cell",4);
    return anchor;
}
inline std::string terrainMacroCompositeMsl() {
#if defined(__EMSCRIPTEN__)
    return {};
#endif
    auto anchor=terrainMacroArrayAnchorMsl();
    auto s=terrainMacroCanonicalCompositeBody(terrainMacroAnalyticBody(true));
    terrainVirtualReplace(s,",texture2d<float> heightTex,MacroRayHit substrate",
        ",texture2d_array<float,access::read> heightTex,uint layer,int2 heightSize,float2 baseHeightUv,"
        "float2 heightDx,float2 heightDy,float2 heightMetric,float4 heightRows,MacroRayHit substrate");
    terrainVirtualReplace(s,"int2 heightSize=int2(heightTex.get_width(),heightTex.get_height());",
        "int2 atlasSize=int2(heightTex.get_width(),heightTex.get_height());\n"
        "    if(layer>=heightTex.get_array_size()||any(heightSize>atlasSize))return result;");
    terrainVirtualReplace(s,"float2 heightLattice=uv*float2(heightSize);","float2 heightLattice=baseHeightUv*float2(heightSize);");
    terrainVirtualReplace(s,"float2 pitchInv=float2(heightSize)/metric.xy;","float2 pitchInv=float2(heightSize)/heightMetric;");
    terrainVirtualReplace(s,
        "float chartFp=max(max(length(mx),length(my)),\n"
        "        max(abs(uv.x*metric.x),abs(uv.y*metric.y))*0.0000002384185791015625f);",
        "float chartFp=max(max(length(heightDx*heightMetric),length(heightDy*heightMetric)),\n"
        "        max(abs(baseHeightUv.x*heightMetric.x),abs(baseHeightUv.y*heightMetric.y))*0.0000002384185791015625f);");
    terrainVirtualReplace(s,"float2 centreUv=(float2(c)+jitter)*grain.x/metric.xy;",
        "float2 centreWorld=(U*centre.x+V*centre.y).xz*grain.x;\n"
        "            float2 centreUv=baseHeightUv+float2(dot(heightRows.xy,centreWorld),dot(heightRows.zw,centreWorld));");
    terrainVirtualReplace(s,"macroAnchorHeight(heightTex,centreUv,heightSize,shape.w,height)",
        "terrainMacroAnchorHeight(heightTex,layer,centreUv,heightSize,shape.w,height)");
    return anchor+s;
}

inline constexpr const char* kTerrainMacroCompositeSlotsGLSL=R"GLSL(
bool terrainMacroHasComposite(TerrainMacroGrainSlot s) {
    return s.keys.w!=0u&&s.pigment.z==1.0;
}
TerrainMacroGrainSlot terrainMacroSubstrateSlot(TerrainMacroGrainSlot s) {
    if(terrainMacroHasComposite(s)){
        s.grain=vec4(1.0,s.detail.zw,s.shape.w);
        s.shape=vec4(s.detail.xy,s.shape.z,s.pigment.w);
        s.pigment.z=0.0;
    }
    return s;
}
bool terrainMacroCompositeEligible(TerrainControlDecoded c,ivec2 cell,vec2 p,vec2 dx,vec2 dy,
        vec3 n,TerrainMacroGrainSlot s) {
    if(!terrainMacroHasComposite(s)||!terrainMacroGrainEligible(c,cell,p,dx,dy,n,s))return false;
    vec2 local=(p*100.0+vec2(u_origin.zw))/float(u_control.w);
    float chartError=max(max(abs(p.x),abs(p.y)),
        max(abs(u_macroChartOffset.x),abs(u_macroChartOffset.y)))*0.0000002384185791015625;
    float margin=(s.shape.w/0.6+2.0*s.grain.x+max(length(dx),length(dy))+chartError)/
        (float(u_control.w)*0.01);
    vec2 f=fract(local);
    return margin<0.5&&all(greaterThan(f,vec2(margin)))&&all(lessThan(f,vec2(1.0-margin)));
}
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainMacroCompositeSlotsMSL="";
#else
inline constexpr const char* kTerrainMacroCompositeSlotsMSL=R"MSL(
static bool terrainMacroHasComposite(TerrainMacroGrainSlot s) {
    return s.keys.w!=0u&&s.pigment.z==1.0f;
}
static TerrainMacroGrainSlot terrainMacroSubstrateSlot(TerrainMacroGrainSlot s) {
    if(terrainMacroHasComposite(s)){
        s.grain=float4(1.0f,s.detail.zw,s.shape.w);
        s.shape=float4(s.detail.xy,s.shape.z,s.pigment.w);
        s.pigment.z=0.0f;
    }
    return s;
}
static bool terrainMacroCompositeEligible(constant U2& u,TerrainControlDecoded c,int2 cell,
        float2 p,float2 dx,float2 dy,float3 n,TerrainMacroGrainSlot s,float2 chartOffset) {
    if(!terrainMacroHasComposite(s)||!terrainMacroGrainEligible(u,c,cell,p,dx,dy,n,s,chartOffset))return false;
    float2 local=(p*100.0f+float2(u.origin.zw))/float(u.control.w);
    float chartError=max(max(abs(p.x),abs(p.y)),max(abs(chartOffset.x),abs(chartOffset.y)))*0.0000002384185791015625f;
    float margin=(s.shape.w/0.6f+2.0f*s.grain.x+max(length(dx),length(dy))+chartError)/
        (float(u.control.w)*0.01f);
    float2 f=fract(local);
    return margin<0.5f&&all(f>float2(margin))&&all(f<float2(1.0f-margin));
}
)MSL";
#endif
} // namespace aiverse::render::shaders
