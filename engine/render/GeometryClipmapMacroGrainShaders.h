// Optional source permutations for the same-ray MACRO granular terrain
// path. No new mesh, geometry selection or shader-side grain implementation.
// Optional native route; the continuous-relief adapter extends these phases.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapMacroReplayShaders.h"
#include "engine/render/TerrainControlMacroGrains.h"

namespace aiverse::render::shaders {
// The checked terrain palette supplies the local geometric frame and the atlas layer.
// Optional ModelDraw normal-map orientation and directional micro-shadow inputs
// are absent from this ABI. Specialize those inputs before binding the terrain chart.
inline std::string terrainMacroAnalyticBody(bool metal) {
#if defined(__EMSCRIPTEN__)
    if(metal)return {};
#endif
    std::string body=metal?macro::kAnalyticMsl:macro::kAnalyticGlsl;
    const auto drop=[&](std::string_view begin,std::string_view end) {
        const auto first=body.find(begin),last=body.find(end,first);
        if(first==body.npos||last==body.npos)throw std::logic_error("Terrain MACRO input contract");
        body.erase(first,last-first);
    };
    drop("float macroMicroSunVisibility(","MacroRayHit macroTraceGrains(");
    drop("    if(shadowStrength>","    return result;\n}");
    terrainVirtualReplace(body,metal?
        ",float3 sunDirection,float shadowStrength,texture2d<float> supportTex,sampler supportSampler,float2 normalOptions":
        ",vec3 sunDirection,float shadowStrength,highp sampler2D supportTex,vec2 normalOptions","");
    terrainVirtualReplace(body,metal?
        "macroSiteNormal(supportTex,supportSampler,normalOptions,(float2(c)+jitter)*grain.x/metric.xy,h)":
        "macroSiteNormal(supportTex,normalOptions,(vec2(c)+jitter)*grain.x/metric.xy,h)",
        metal?"float3(0,0,1)":"vec3(0,0,1)");
    // The checked CPU/ray visibility palette currently describes ellipsoids.
    // keys.w on this ABI is the height atlas layer and must never select geometry.
    terrainVirtualReplace(body,"keys.w&=255u;","keys.w=0u;");
    return body;
}

inline constexpr const char* kTerrainMacroGrainGLSL=R"GLSL(
struct TerrainMacroGrainSlot {
    vec4 metric,detail; uvec4 keys; vec4 grain,shape,view,pigment;
};
layout(std140) uniform U6 { TerrainMacroGrainSlot u_terrainGrains[32]; };
bool terrainMacroGrainEligible(TerrainControlDecoded c,ivec2 cell,vec2 p,vec2 dx,vec2 dy,
        vec3 n,TerrainMacroGrainSlot mp) {
    // No ambiguous material, detile chart, far/default cell or slope.
    if(!c.noDetile||c.rotation!=0u||c.scaleCode!=3u||
       (c.weight>0.0&&c.weight<1.0&&c.baseSlot!=c.overlaySlot)||
       n.y<=0.99999||mp.grain.x<=0.0||mp.keys.z!=3u||u_control.w<=0)return false;
    ivec2 rel=cell-u_control.xy;
    if(any(lessThan(rel,ivec2(0)))||any(greaterThanEqual(rel,ivec2(u_control.z))))return false;
    vec2 local=(p*100.0+vec2(u_origin.zw))/float(u_control.w);
    vec2 chart=p+u_macroChartOffset.xy;
    if(!macroFinite2(local)||!macroFinite2(chart)||!macroFinite2(dx)||!macroFinite2(dy))return false;
    // Refuse the full 3x3 neighbourhood near categorical boundaries.
    // Also account for the original pixel footprint and float chartError
    // of BOTH operands of the rebased chart, not only their sum.
    float spacing=float(u_control.w)*0.01;
    float fp=max(length(dx),length(dy));
    float chartError=max(max(abs(p.x),abs(p.y)),
        max(abs(u_macroChartOffset.x),abs(u_macroChartOffset.y)))*0.0000002384185791015625;
    float margin=(2.0*mp.grain.x+fp+chartError)/spacing;
    vec2 f=fract(local);
    return chartError<mp.grain.x*0.125&&margin<0.5&&
        all(greaterThan(f,vec2(margin)))&&all(lessThan(f,vec2(1.0-margin)));
}
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainMacroGrainMSL="";
#else
inline constexpr const char* kTerrainMacroGrainMSL=R"MSL(
struct TerrainMacroGrainSlot {
    float4 metric,detail; uint4 keys; float4 grain,shape,view,pigment;
};
struct TerrainMacroGrainU { TerrainMacroGrainSlot slots[32]; };
static bool terrainMacroGrainEligible(constant U2& u,TerrainControlDecoded c,int2 cell,
        float2 p,float2 dx,float2 dy,float3 n,TerrainMacroGrainSlot mp,float2 chartOffset) {
    if(!c.noDetile||c.rotation!=0u||c.scaleCode!=3u||
       (c.weight>0.0f&&c.weight<1.0f&&c.baseSlot!=c.overlaySlot)||
       n.y<=0.99999f||mp.grain.x<=0.0f||mp.keys.z!=3u||u.control.w<=0)return false;
    int2 rel=cell-u.control.xy;
    if(any(rel<int2(0))||any(rel>=int2(u.control.z)))return false;
    float2 local=(p*100.0f+float2(u.origin.zw))/float(u.control.w);
    float2 chart=p+chartOffset;
    if(!macroFinite2(local)||!macroFinite2(chart)||!macroFinite2(dx)||!macroFinite2(dy))return false;
    float spacing=float(u.control.w)*0.01f;
    float fp=max(length(dx),length(dy));
    float chartError=max(max(abs(p.x),abs(p.y)),
        max(abs(chartOffset.x),abs(chartOffset.y)))*0.0000002384185791015625f;
    float margin=(2.0f*mp.grain.x+fp+chartError)/spacing;
    float2 frac=fract(local);
    return chartError<mp.grain.x*0.125f&&margin<0.5f&&
        all(frac>float2(margin))&&all(frac<float2(1.0f-margin));
}
)MSL";
#endif

// None is the main native colour path; the other three are scratch
// permutations. Base never changes depth. Candidate only certifies a
// complete analytical hit; all misses still rasterize the ordinary depth.
inline GeometryClipmapPbrShaderSource geometryClipmapMacroGrainShaderSource(
        bool transition,bool virtualColor,bool far,macro::TileModelPass phase) {
    const bool main=phase==macro::TileModelPass::None;
    const bool native=phase==macro::TileModelPass::NativeCentre;
    const bool candidate=phase==macro::TileModelPass::Candidate;
    const bool trace=main||native||candidate;
    if(!main&&!macro::validTileModelPass(phase))throw std::logic_error("Terrain grain phase");
    auto s=main?geometryClipmapMacroShaderSource(transition,virtualColor,far):
        geometryClipmapMacroReplayShaderSource(transition,virtualColor,far,true,native);
    terrainVirtualReplace(s.fragment,"void main() {",terrainMacroAnalyticBody(false)+
        kTerrainMacroGrainGLSL+"\nvoid main() {");
#if !defined(__EMSCRIPTEN__)
    const std::string entry=main||native?"fragment float4 fs_main(VOut in [[stage_in]],":
        "fragment TerrainMacroTileOut fs_main(VOut in [[stage_in]],";
    terrainVirtualReplace(s.metal,entry,terrainMacroAnalyticBody(true)+kTerrainMacroGrainMSL+entry+
        "constant TerrainMacroGrainU& macroGrains [[buffer(7)]],");
#endif
    // Invalid material controls may render the authored default, but
    // cannot certify this fragment's analytic material identity.
    terrainVirtualReplace(s.fragment,
        "    if((u_flags.y&(1u<<c.baseSlot))==0u||(u_flags.y&(1u<<c.overlaySlot))==0u)",
        "    bool macroControlValid=(u_flags.y&(1u<<c.baseSlot))!=0u&&(u_flags.y&(1u<<c.overlaySlot))!=0u;\n"
        "    if(!macroControlValid)");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "    if((u.flags.y&(1u<<c.baseSlot))==0u||(u.flags.y&(1u<<c.overlaySlot))==0u)",
        "    bool macroControlValid=(u.flags.y&(1u<<c.baseSlot))!=0u&&(u.flags.y&(1u<<c.overlaySlot))!=0u;\n"
        "    if(!macroControlValid)");
#endif
    const std::string anchor="    TerrainControlSurface s;\n    if(c.weight>=1.0)";
    std::string g=R"GLSL(    uint macroSlot=c.weight>=1.0?c.overlaySlot:c.baseSlot;
    TerrainMacroGrainSlot mg=u_terrainGrains[int(macroSlot)];
    vec3 macroGeom=terrainControlSafeNormal(cross(px,py));
    if(macroGeom.y<0.0)macroGeom=-macroGeom;
    bool macroTerrainEligible=macroControlValid&&terrainMacroGrainEligible(c,cell,p,dx,dy,macroGeom,mg);
    float macroTerrainDepth=gl_FragCoord.z;
    vec3 macroTerrainPosition=v_position,macroTerrainNormal=macroGeom;
    bool macroTerrainHit=false;
)GLSL";
#if !defined(__EMSCRIPTEN__)
    std::string m=R"MSL(    uint macroSlot=c.weight>=1.0f?c.overlaySlot:c.baseSlot;
    TerrainMacroGrainSlot mg=macroGrains.slots[macroSlot];
    float3 macroGeom=terrainControlSafeNormal(cross(px,py));
    if(macroGeom.y<0.0f)macroGeom=-macroGeom;
    bool macroTerrainEligible=macroControlValid&&terrainMacroGrainEligible(u,c,cell,p,dx,dy,macroGeom,mg,
        macroTerrain.chartOffset.xy);
    float macroTerrainDepth=in.position.z;
    float3 macroTerrainPosition=in.world,macroTerrainNormal=macroGeom;
    bool macroTerrainHit=false;
)MSL";
#endif
    if(trace){
        g+=R"GLSL(    if(macroTerrainEligible) {
        MacroRayHit hit=macroTraceGrains(v_position,macroGeom,p+u_macroChartOffset.xy,px,py,dx,dy,
            u_camPos.xyz,true,gl_FragCoord.z,u_viewProj,mg.metric,mg.keys,mg.grain,mg.shape,mg.view);
        macroTerrainHit=hit.hit&&hit.grainHit&&hit.traceComplete;
        if(macroTerrainHit) {
            macroTerrainDepth=hit.depth;macroTerrainPosition=hit.position;macroTerrainNormal=hit.normal;
            p=hit.position.xz;
            float stretch=max(1.0,hit.localFootprint/max(max(length(dx),length(dy)),1e-20));
            dx*=stretch;dy*=stretch;
        }
    }
)GLSL";
#if !defined(__EMSCRIPTEN__)
        m+=R"MSL(    if(macroTerrainEligible) {
        MacroRayHit hit=macroTraceGrains(in.world,macroGeom,p+macroTerrain.chartOffset.xy,px,py,dx,dy,
            f.camPos.xyz,true,in.position.z,f.viewProj,mg.metric,mg.keys,mg.grain,mg.shape,mg.view);
        macroTerrainHit=hit.hit&&hit.grainHit&&hit.traceComplete;
        if(macroTerrainHit) {
            macroTerrainDepth=hit.depth;macroTerrainPosition=hit.position;macroTerrainNormal=hit.normal;
            p=hit.position.xz;
            float stretch=max(1.0f,hit.localFootprint/max(max(length(dx),length(dy)),1e-20f));
            dx*=stretch;dy*=stretch;
        }
    }
)MSL";
#endif
    }
    terrainVirtualReplace(s.fragment,anchor,g+anchor);
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,anchor,m+anchor);
#endif
    const std::string normal="    vec3 normal=terrainControlSafeNormal(tangent*s.normal.x+bitangent*s.normal.y+g*max(s.normal.z,0.001));";
#if !defined(__EMSCRIPTEN__)
    const std::string normalM="    float3 normal=terrainControlSafeNormal(tangent*s.normal.x+bitangent*s.normal.y+g*max(s.normal.z,0.001));";
#endif
    terrainVirtualReplace(s.fragment,normal,normal+"\n    if(macroTerrainHit)normal=macroRotateNormal(normal,g,macroTerrainNormal);");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,normalM,normalM+"\n    if(macroTerrainHit)normal=macroRotateNormal(normal,g,macroTerrainNormal);");
#endif
    // Sample existing terrain material at the hit chart; retain its PBR
    // and procedural colour once, rather than adding the appearance twice.
    terrainVirtualReplace(s.fragment,"u_camPos.xyz-v_position","u_camPos.xyz-macroTerrainPosition",2);
    terrainVirtualReplace(s.fragment,"shadowAt(v_position,g)","shadowAt(macroTerrainPosition,g)");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"f.camPos.xyz-in.world","f.camPos.xyz-macroTerrainPosition",2);
    terrainVirtualReplace(s.metal,"shadowAt(f,in.world,g,","shadowAt(f,macroTerrainPosition,g,");
#endif
    const std::string colour="o_colour=vec4(rtsEncodeScene(rtsToneScene(col,u_skyColor.w>0.5)),1.0);";
#if !defined(__EMSCRIPTEN__)
    const std::string colourM="return float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);";
#endif
    if(trace)terrainVirtualReplace(s.fragment,colour,"gl_FragDepth=macroTerrainDepth;\n    "+colour);
    if(!main){
        const std::string state=candidate?"(macroTerrainHit?1.0:0.0)":"(macroTerrainEligible?2.0:1.0)";
        terrainVirtualReplace(s.fragment,"vec4(gl_FragCoord.z,macroTileOwner.xy,macroTileOwner.w)",
            "vec4(macroTerrainDepth,macroTileOwner.xy,"+state+")");
    }
#if !defined(__EMSCRIPTEN__)
    if(main){
        terrainVirtualReplace(s.metal,"fragment float4 fs_main(VOut in [[stage_in]],",
            "struct TerrainMacroMainOut { float4 color [[color(0)]]; float depth [[depth(any)]]; };\n"
            "fragment TerrainMacroMainOut fs_main(VOut in [[stage_in]],");
        terrainVirtualReplace(s.metal,colourM,
            "TerrainMacroMainOut o; o.color=float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);"
            " o.depth=macroTerrainDepth; return o;");
    }else if(native){
        terrainVirtualReplace(s.metal,"fragment float4 fs_main(VOut in [[stage_in]],",
            "struct TerrainMacroNativeOut { float4 metadata [[color(0)]]; float depth [[depth(any)]]; };\n"
            "fragment TerrainMacroNativeOut fs_main(VOut in [[stage_in]],");
        terrainVirtualReplace(s.metal,"return float4(in.position.z,macroTile.owner.xy,macroTile.owner.w);",
            "TerrainMacroNativeOut o; o.metadata=float4(macroTerrainDepth,macroTile.owner.xy,macroTerrainEligible?2.0f:1.0f);"
            " o.depth=macroTerrainDepth; return o;");
    }else {
        if(candidate)terrainVirtualReplace(s.metal,"float4 metadata [[color(1)]]; };",
            "float4 metadata [[color(1)]]; float depth [[depth(any)]]; };");
        terrainVirtualReplace(s.metal,"o.metadata=float4(in.position.z,macroTile.owner.xy,macroTile.owner.w);return o;",
            candidate?"o.metadata=float4(macroTerrainDepth,macroTile.owner.xy,macroTerrainHit?1.0f:0.0f);"
                      " o.depth=macroTerrainDepth;return o;":
                      "o.metadata=float4(macroTerrainDepth,macroTile.owner.xy,macroTerrainEligible?2.0f:1.0f);return o;");
    }
#endif
    return s;
}
} // namespace aiverse::render::shaders
