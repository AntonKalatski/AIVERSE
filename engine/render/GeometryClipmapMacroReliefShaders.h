// Array adapter for the canonical MACRO continuous height ray. Keep the
// existing grain, PBR, tile crop and depth/metadata ABI. No second solver.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapMacroGrainShaders.h"
#include "engine/render/GeometryClipmapMacroCombinedReliefShaders.h"
#include "engine/render/GeometryClipmapMacroCompositeShaders.h"
#include "engine/render/TerrainControlMacroRelief.h"
#include "engine/render/MacroReliefShaders.h"

namespace aiverse::render::shaders {

inline std::string terrainMacroHeightGlsl() {
    std::string g=macro::kHeightReliefGlsl;
    terrainVirtualReplace(g,"uniform highp sampler2D tex13;","uniform highp sampler2DArray tex14;");
    terrainVirtualReplace(g,"texelFetch(heightTex,p,0)","texelFetch(heightTex,ivec3(p,layer),0)");
    terrainVirtualReplace(g,"vec4 shape,vec4 view,float grainCell,bool denseAuthored,uint fineSeed,highp sampler2D heightTex)",
        "vec4 shape,vec4 view,highp sampler2DArray heightTex,int layer)");
    terrainVirtualReplace(g,"ivec2 size=textureSize(heightTex,0);",
        "ivec3 atlasSize=textureSize(heightTex,0);\n"
        "    ivec2 size=ivec2(shape.xy);\n"
        "    if(layer<0||layer>=atlasSize.z||any(greaterThan(size,atlasSize.xy)))return result;");
    terrainVirtualReplace(g,"highp sampler2D heightTex,ivec2 cell","highp sampler2DArray heightTex,int layer,ivec2 cell",2);
    terrainVirtualReplace(g,"macroHeightTexel(heightTex,","macroHeightTexel(heightTex,layer,",5);
    terrainVirtualReplace(g,"macroFineHeight(heightTex,","macroFineHeight(heightTex,layer,",4);
    terrainVirtualReplace(g,"bool fineChart=relief.x","float grainCell=0.0;bool denseAuthored=false;uint fineSeed=0u;\n    bool fineChart=relief.x");
    return g;
}
inline std::string terrainMacroHeightMsl() {
#if defined(__EMSCRIPTEN__)
    return {};
#endif
    std::string m=macro::kHeightReliefMsl;
    terrainVirtualReplace(m,"heightTex.read(uint2(p),0)","heightTex.read(uint2(p),layer,0)");
    terrainVirtualReplace(m,"float4 shape,float4 view,float grainCell,bool denseAuthored,uint fineSeed,texture2d<float> heightTex)",
        "float4 shape,float4 view,texture2d_array<float,access::read> heightTex,uint layer)");
    terrainVirtualReplace(m,"int2 size=int2(heightTex.get_width(),heightTex.get_height());",
        "int2 atlasSize=int2(heightTex.get_width(),heightTex.get_height());\n"
        "    int2 size=int2(shape.xy);\n"
        "    if(layer>=heightTex.get_array_size()||any(size>atlasSize))return result;");
    terrainVirtualReplace(m,"texture2d<float> heightTex,int2 cell","texture2d_array<float,access::read> heightTex,uint layer,int2 cell",2);
    terrainVirtualReplace(m,"macroHeightTexel(heightTex,","macroHeightTexel(heightTex,layer,",5);
    terrainVirtualReplace(m,"macroFineHeight(heightTex,","macroFineHeight(heightTex,layer,",4);
    terrainVirtualReplace(m,"bool fineChart=relief.x","float grainCell=0.0;bool denseAuthored=false;uint fineSeed=0u;\n    bool fineChart=relief.x");
    return m;
}

// The canonical solver reconstructs and validates the locally orthogonal
// physical chart from actual derivatives. First refuse ambiguous controls,
// unresolved/far material samples, or crossing the current categorical
// cell during the entire positive ray interval. Rotation is supported by
// the actual terrain phase table. Non-neutral scaling and mixed/detiled
// fields use the separately certified combined field; steep/nonmetric
// or uncertified fields retain ordinary depth.
inline constexpr const char* kTerrainMacroReliefGuardGLSL=R"GLSL(
bool terrainMacroReliefEligible(TerrainControlDecoded c,ivec2 cell,vec2 p,vec2 dx,vec2 dy,
        vec3 n,TerrainMacroGrainSlot mp,vec2 uv,vec2 ux,vec2 uy) {
    if(!c.noDetile||c.scaleCode!=3u||
       (c.weight>0.0&&c.weight<1.0&&c.baseSlot!=c.overlaySlot)||
       n.y<=0.99||mp.keys.w==0u||mp.keys.z<2u||mp.grain.w<=0.0||u_control.w<=0)return false;
    ivec2 rel=cell-u_control.xy;
    if(any(lessThan(rel,ivec2(0)))||any(greaterThanEqual(rel,ivec2(u_control.z))))return false;
    if(!macroFinite2(uv)||!macroFinite2(ux)||!macroFinite2(uy))return false;
    vec2 local=(p*100.0+vec2(u_origin.zw))/float(u_control.w);
    if(!macroFinite2(local)||!macroFinite2(dx)||!macroFinite2(dy))return false;
    float fp=max(length(dx),length(dy));
    float spacing=float(u_control.w)*0.01;
    float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625;
    float margin=(mp.grain.w/0.6+fp+chartError)/spacing;
    float pitch=min(mp.metric.x/mp.shape.x,mp.metric.y/mp.shape.y);
    // Keep the entire possible hit chart in the fully detailed PBR route.
    float travel=mp.grain.w/(0.6*min(mp.metric.x,mp.metric.y));
    vec2 f=fract(local);
    return pitch>0.0&&chartError<pitch*0.125&&margin<0.5&&
        max(abs(uv.x),abs(uv.y))+travel<1024.0&&max(length(ux),length(uy))<=1.0&&
        all(greaterThan(f,vec2(margin)))&&all(lessThan(f,vec2(1.0-margin)));
}
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainMacroReliefGuardMSL="";
#else
inline constexpr const char* kTerrainMacroReliefGuardMSL=R"MSL(
static bool terrainMacroReliefEligible(constant U2& u,TerrainControlDecoded c,int2 cell,
        float2 p,float2 dx,float2 dy,float3 n,TerrainMacroGrainSlot mp,float2 uv,float2 ux,float2 uy) {
    if(!c.noDetile||c.scaleCode!=3u||
       (c.weight>0.0f&&c.weight<1.0f&&c.baseSlot!=c.overlaySlot)||
       n.y<=0.99f||mp.keys.w==0u||mp.keys.z<2u||mp.grain.w<=0.0f||u.control.w<=0)return false;
    int2 rel=cell-u.control.xy;
    if(any(rel<int2(0))||any(rel>=int2(u.control.z)))return false;
    if(!macroFinite2(uv)||!macroFinite2(ux)||!macroFinite2(uy))return false;
    float2 local=(p*100.0f+float2(u.origin.zw))/float(u.control.w);
    if(!macroFinite2(local)||!macroFinite2(dx)||!macroFinite2(dy))return false;
    float fp=max(length(dx),length(dy));
    float spacing=float(u.control.w)*0.01f;
    float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625f;
    float margin=(mp.grain.w/0.6f+fp+chartError)/spacing;
    float pitch=min(mp.metric.x/mp.shape.x,mp.metric.y/mp.shape.y);
    float travel=mp.grain.w/(0.6f*min(mp.metric.x,mp.metric.y));
    float2 frac=fract(local);
    return pitch>0.0f&&chartError<pitch*0.125f&&margin<0.5f&&
        max(abs(uv.x),abs(uv.y))+travel<1024.0f&&max(length(ux),length(uy))<=1.0f&&
        all(frac>float2(margin))&&all(frac<float2(1.0f-margin));
}
)MSL";
#endif

inline GeometryClipmapPbrShaderSource geometryClipmapMacroReliefShaderSource(
        bool transition,bool vt,bool far,macro::TileModelPass phase) {
    auto s=geometryClipmapMacroGrainShaderSource(transition,vt,far,phase);
    using Phase=macro::TileModelPass;
#if !defined(__EMSCRIPTEN__)
    const bool main=phase==Phase::None,native=phase==Phase::NativeCentre;
#endif
    const bool trace=phase!=Phase::Base;
    // VT variants already declare the canonical four-tap helper. Direct
    // variants use the SAME helper rather than another detile hash/phase.
    const std::string combinedG=std::string(vt?"":kTerrainVirtualTapGLSL)+
        macro::kBoundedReliefSearchGlsl+kTerrainMacroCombinedReliefGLSL;
#if !defined(__EMSCRIPTEN__)
    const std::string combinedM=std::string(vt?"":kTerrainVirtualTapMSL)+
        macro::kBoundedReliefSearchMsl+kTerrainMacroCombinedReliefMSL;
#endif
    terrainVirtualReplace(s.fragment,"void main() {",
        terrainMacroHeightGlsl()+kTerrainMacroReliefGuardGLSL+kTerrainMacroCompositeSlotsGLSL+
        terrainMacroCompositeGlsl()+combinedG+"\nvoid main() {");
#if !defined(__EMSCRIPTEN__)
    const std::string marker=main?"struct TerrainMacroMainOut {":
        native?"struct TerrainMacroNativeOut {":"struct TerrainMacroGrainSlot {";
    // In MRT variants the output struct predates the grain kernel;
    // inject after the slot/guard declarations, before the entry.
    if(main||native)terrainVirtualReplace(s.metal,marker,
        terrainMacroHeightMsl()+kTerrainMacroReliefGuardMSL+kTerrainMacroCompositeSlotsMSL+
        terrainMacroCompositeMsl()+combinedM+marker);
    else {
        const std::string entry="fragment TerrainMacroTileOut fs_main(VOut in [[stage_in]],";
        terrainVirtualReplace(s.metal,entry,terrainMacroHeightMsl()+kTerrainMacroReliefGuardMSL+kTerrainMacroCompositeSlotsMSL+
        terrainMacroCompositeMsl()+combinedM+entry);
    }
    terrainVirtualReplace(s.metal,"constant TerrainMacroGrainU& macroGrains [[buffer(7)]],",
        "constant TerrainMacroGrainU& macroGrains [[buffer(7)]],"
        "texture2d_array<float,access::read> tex14 [[texture(14)]],");
#endif
    terrainVirtualReplace(s.fragment,
        "bool macroTerrainEligible=macroControlValid&&terrainMacroGrainEligible(c,cell,p,dx,dy,macroGeom,mg);",
        R"GLSL(int macroPhaseX=int(c.rotation*8u+c.scaleCode)*3;
    vec4 macroRows=texelFetch(tex6,ivec2(macroPhaseX,int(macroSlot)),0);
    vec2 macroPhase=texelFetch(tex6,ivec2(macroPhaseX+1,int(macroSlot)),0).xy;
    vec2 reliefUV=macroPhase+vec2(dot(macroRows.xy,p),dot(macroRows.zw,p));
    vec2 reliefDx=vec2(dot(macroRows.xy,dx),dot(macroRows.zw,dx));
    vec2 reliefDy=vec2(dot(macroRows.xy,dy),dot(macroRows.zw,dy));
    TerrainMacroGrainSlot ms=terrainMacroSubstrateSlot(mg);
    bool macroTerrainGrainHit=false;
    bool macroCombinedRequested=!c.noDetile||c.scaleCode!=3u||
        (c.weight>0.0&&c.weight<1.0&&c.baseSlot!=c.overlaySlot);
    TerrainMacroCombinedRay macroCombinedRay;
    bool macroCombinedEligible=false;
    bool macroBlendHeightDirect=true;
    if(macroControlValid&&macroCombinedRequested)
        macroCombinedEligible=terrainMacroPrepareCombined(c,cell,v_position,macroGeom,px,py,u_camPos.xyz,
            macroBlendHeightDirect,ms,terrainMacroSubstrateSlot(u_terrainGrains[int(c.overlaySlot)]),macroCombinedRay);
    bool macroTerrainEligible=macroControlValid&&(macroCombinedRequested?macroCombinedEligible:
        (mg.keys.w==0u?terrainMacroGrainEligible(c,cell,p,dx,dy,macroGeom,mg):
        terrainMacroReliefEligible(c,cell,p,dx,dy,macroGeom,ms,reliefUV,reliefDx,reliefDy)));)GLSL");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,
        "bool macroTerrainEligible=macroControlValid&&terrainMacroGrainEligible(u,c,cell,p,dx,dy,macroGeom,mg,\n        macroTerrain.chartOffset.xy);",
        R"MSL(uint macroPhaseX=(c.rotation*8u+c.scaleCode)*3u;
    float4 macroRows=tex6.read(uint2(macroPhaseX,macroSlot),0);
    float2 macroPhase=tex6.read(uint2(macroPhaseX+1,macroSlot),0).xy;
    float2 reliefUV=macroPhase+float2(dot(macroRows.xy,p),dot(macroRows.zw,p));
    float2 reliefDx=float2(dot(macroRows.xy,dx),dot(macroRows.zw,dx));
    float2 reliefDy=float2(dot(macroRows.xy,dy),dot(macroRows.zw,dy));
    TerrainMacroGrainSlot ms=terrainMacroSubstrateSlot(mg);
    bool macroTerrainGrainHit=false;
    bool macroCombinedRequested=!c.noDetile||c.scaleCode!=3u||
        (c.weight>0.0f&&c.weight<1.0f&&c.baseSlot!=c.overlaySlot);
    TerrainMacroCombinedRay macroCombinedRay;
    bool macroCombinedEligible=false;
    bool macroBlendHeightDirect=true;
    if(macroControlValid&&macroCombinedRequested)
        macroCombinedEligible=terrainMacroPrepareCombined(u,tex6,c,cell,in.world,macroGeom,px,py,f.camPos.xyz,
            macroBlendHeightDirect,ms,terrainMacroSubstrateSlot(macroGrains.slots[c.overlaySlot]),macroCombinedRay);
    bool macroTerrainEligible=macroControlValid&&(macroCombinedRequested?macroCombinedEligible:
        (mg.keys.w==0u?terrainMacroGrainEligible(u,c,cell,p,dx,dy,macroGeom,mg,macroTerrain.chartOffset.xy):
        terrainMacroReliefEligible(u,c,cell,p,dx,dy,macroGeom,ms,reliefUV,reliefDx,reliefDy)));)MSL");
#endif
    // The PBR shader already uses the negative VT layer sentinel to
    // sample the bound direct height array. Read that exact immutable
    // U3 routing decision, rather than infer continuity from VT residency
    // or from the availability of a direct fallback texture.
    if(vt){
        terrainVirtualReplace(s.fragment,"bool macroBlendHeightDirect=true;",
            "bool macroBlendHeightDirect=(u_virtualLayers[int(macroSlot)].z==-1||u_virtualLayers[int(macroSlot)].w==1)&&"
            "(u_virtualLayers[int(c.overlaySlot)].z==-1||u_virtualLayers[int(c.overlaySlot)].w==1);");
#if !defined(__EMSCRIPTEN__)
        terrainVirtualReplace(s.metal,"bool macroBlendHeightDirect=true;",
            "bool macroBlendHeightDirect=(v.virtualLayers[macroSlot].z==-1||v.virtualLayers[macroSlot].w==1)&&"
            "(v.virtualLayers[c.overlaySlot].z==-1||v.virtualLayers[c.overlaySlot].w==1);");
#endif
    }
    if(trace){
        terrainVirtualReplace(s.fragment,
            "MacroRayHit hit=macroTraceGrains(v_position,macroGeom,p+u_macroChartOffset.xy,px,py,dx,dy,\n"
            "            u_camPos.xyz,true,gl_FragCoord.z,u_viewProj,mg.metric,mg.keys,mg.grain,mg.shape,mg.view);",
            R"GLSL(MacroRayHit hit;
        if(macroCombinedRequested)hit=terrainMacroTraceCombined(macroCombinedRay,v_position,macroGeom,
            gl_FragCoord.z,u_viewProj,mg.shape.z);
        else if(mg.keys.w!=0u){
            hit=macroTraceHeight(v_position,macroGeom,reliefUV,px,py,reliefDx,reliefDy,
                u_camPos.xyz,true,gl_FragCoord.z,u_viewProj,ms.metric,ms.grain,ms.shape,ms.view,tex14,int(ms.keys.w)-1);
            if(hit.traceComplete&&terrainMacroCompositeEligible(c,cell,p,dx,dy,macroGeom,mg))
                hit=terrainMacroTraceAnchoredGrains(v_position,macroGeom,p+u_macroChartOffset.xy,px,py,dx,dy,
                    u_camPos.xyz,true,gl_FragCoord.z,u_viewProj,vec4(1.0,1.0,mg.metric.zw),mg.keys,
                    mg.grain,mg.shape,mg.view,tex14,int(mg.keys.w)-1,ivec2(ms.shape.xy),
                    reliefUV,reliefDx,reliefDy,ms.metric.xy,macroRows,hit,0.0);
        }
        else hit=macroTraceGrains(v_position,macroGeom,p+u_macroChartOffset.xy,px,py,dx,dy,
            u_camPos.xyz,true,gl_FragCoord.z,u_viewProj,mg.metric,mg.keys,mg.grain,mg.shape,mg.view);)GLSL");
#if !defined(__EMSCRIPTEN__)
        terrainVirtualReplace(s.metal,
            "MacroRayHit hit=macroTraceGrains(in.world,macroGeom,p+macroTerrain.chartOffset.xy,px,py,dx,dy,\n"
            "            f.camPos.xyz,true,in.position.z,f.viewProj,mg.metric,mg.keys,mg.grain,mg.shape,mg.view);",
            R"MSL(MacroRayHit hit;
        if(macroCombinedRequested)hit=terrainMacroTraceCombined(tex14,tex5,repeatSampler,macroCombinedRay,in.world,macroGeom,
            in.position.z,f.viewProj,mg.shape.z);
        else if(mg.keys.w!=0u){
            hit=macroTraceHeight(in.world,macroGeom,reliefUV,px,py,reliefDx,reliefDy,
                f.camPos.xyz,true,in.position.z,f.viewProj,ms.metric,ms.grain,ms.shape,ms.view,tex14,ms.keys.w-1u);
            if(hit.traceComplete&&terrainMacroCompositeEligible(u,c,cell,p,dx,dy,macroGeom,mg,macroTerrain.chartOffset.xy))
                hit=terrainMacroTraceAnchoredGrains(in.world,macroGeom,p+macroTerrain.chartOffset.xy,px,py,dx,dy,
                    f.camPos.xyz,true,in.position.z,f.viewProj,float4(1.0f,1.0f,mg.metric.zw),mg.keys,
                    mg.grain,mg.shape,mg.view,tex14,mg.keys.w-1u,int2(ms.shape.xy),
                    reliefUV,reliefDx,reliefDy,ms.metric.xy,macroRows,hit,0.0);
        }
        else hit=macroTraceGrains(in.world,macroGeom,p+macroTerrain.chartOffset.xy,px,py,dx,dy,
            f.camPos.xyz,true,in.position.z,f.viewProj,mg.metric,mg.keys,mg.grain,mg.shape,mg.view);)MSL");
#endif
        terrainVirtualReplace(s.fragment,"macroTerrainHit=hit.hit&&hit.grainHit&&hit.traceComplete;",
            "macroTerrainHit=hit.hit&&hit.traceComplete&&(mg.keys.w!=0u||hit.grainHit);\n"
            "        macroTerrainGrainHit=macroTerrainHit&&hit.grainHit;");
#if !defined(__EMSCRIPTEN__)
        terrainVirtualReplace(s.metal,"macroTerrainHit=hit.hit&&hit.grainHit&&hit.traceComplete;",
            "macroTerrainHit=hit.hit&&hit.traceComplete&&(mg.keys.w!=0u||hit.grainHit);\n"
            "        macroTerrainGrainHit=macroTerrainHit&&hit.grainHit;");
#endif
        // The combined ray used fixed explicit gradients for actual height
        // contrast weights. The final PBR evaluation must keep those SAME
        // gradients rather than change the blended field after the hit.
        terrainVirtualReplace(s.fragment,"dx*=stretch;dy*=stretch;",
            "if(!macroCombinedRequested){dx*=stretch;dy*=stretch;}");
#if !defined(__EMSCRIPTEN__)
        terrainVirtualReplace(s.metal,"dx*=stretch;dy*=stretch;",
            "if(!macroCombinedRequested){dx*=stretch;dy*=stretch;}");
#endif
    }
    // Height was derived from the normal/height material: preserve PBR's
    // sampled normal at the hit instead of applying the same slope twice.
    terrainVirtualReplace(s.fragment,"if(macroTerrainHit)normal=macroRotateNormal(normal,g,macroTerrainNormal);",
        "if(macroTerrainGrainHit)normal=macroRotateNormal(normal,g,macroTerrainNormal);");
#if !defined(__EMSCRIPTEN__)
    terrainVirtualReplace(s.metal,"if(macroTerrainHit)normal=macroRotateNormal(normal,g,macroTerrainNormal);",
        "if(macroTerrainGrainHit)normal=macroRotateNormal(normal,g,macroTerrainNormal);");
#endif
    return s;
}
} // namespace aiverse::render::shaders
