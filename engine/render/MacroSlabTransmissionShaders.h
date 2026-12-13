#pragma once
#include "engine/gfx/MetalShaderSource.h"
// Separate opt-in alpha-blended HDR slab permutation. Does not use the
// opaque MACRO depth/appearance ABI, and does not change source coverage.
#include "MacroAppearanceShaders.h"
namespace aiverse::render::macro {
inline constexpr const char* kSlabGlsl=R"GLSL(
layout(std140) uniform U6 { vec4 macro_slabLayer; vec4 macro_slabAbsorption; };
float macroSlabFresnel(float ior,float cosine){
    if(ior==1.0)return 0.0;
    float ci=clamp(cosine,0.0,1.0);
    if(ci<=0.0)return 1.0;
    float ct=sqrt(max(0.0,1.0-(1.0-ci*ci)/(ior*ior)));
    float rs=(ci-ior*ct)/(ci+ior*ct),rp=(ior*ci-ct)/(ior*ci+ct);
    return clamp(0.5*(rs*rs+rp*rp),0.0,1.0);
}
bool macroSlabProject(mat4 vp,vec3 p,vec3 depthConvention,out vec2 uv,out float depth){
    vec4 clip=vp*vec4(p,1.0);
    if(!(!any(isnan(clip))&&!any(isinf(clip)))||!(clip.w>0.0))return false;
    uv=clip.xy/clip.w*0.5+0.5;
    depth=clip.z/clip.w*depthConvention.y+depthConvention.z;
    return (!any(isnan(uv))&&!any(isinf(uv)))&&(!isnan(depth)&&!isinf(depth))&&depth>=0.0&&depth<1.0;
}
// Read depth and HDR from the SAME pixel. Reject off-screen and any
// opaque sample in front of the virtual back interface of the slab.
bool macroSlabBackground(vec2 uv,ivec2 size,float flip,float exitDepth,out vec3 background){
    if(!(!any(isnan(uv))&&!any(isinf(uv)))||any(lessThan(uv,vec2(0.0)))||any(greaterThanEqual(uv,vec2(1.0))))return false;
    if(flip>0.5)uv.y=1.0-uv.y;
    ivec2 index=clamp(ivec2(floor(uv*vec2(size))),ivec2(0),size-ivec2(1));
    
    float depth=texelFetch(tex12,index,0).r;
    if(!(!isnan(depth)&&!isinf(depth))||depth>1.0||!(depth>exitDepth+0.000001))return false;
    background=texelFetch(tex11,index,0).rgb;
    return (!any(isnan(background))&&!any(isinf(background)));
}
bool macroSlabTransmission(mat4 vp,vec3 depthConvention,vec3 position,vec3 normal,vec3 incident,
        vec4 layer,vec3 absorption,out vec3 transmitted){
    transmitted=vec3(0.0);
    float ci=-dot(incident,normal);
    if(!(ci>=0.05)||!(!any(isnan(position))&&!any(isinf(position)))||!(!any(isnan(normal))&&!any(isinf(normal)))||!(!any(isnan(incident))&&!any(isinf(incident))))return false;
    ci=min(ci,1.0);
    float eta=1.0/layer.x;
    float ct=sqrt(max(0.0,1.0-eta*eta*(1.0-ci*ci)));
    if(!(ct>0.0))return false;
    float path=layer.y/ct;
    vec3 inside=incident*eta+normal*(eta*ci-ct);
    vec3 exitOffset=inside*path,offset=exitOffset-incident*(layer.y/ci);
    vec2 centre,shifted,exitUv;float baseDepth,shiftDepth,exitDepth;
    if(!macroSlabProject(vp,position,depthConvention,centre,baseDepth)||
       !macroSlabProject(vp,position+exitOffset,depthConvention,exitUv,exitDepth))return false;
    if(!macroSlabProject(vp,position+offset,depthConvention,shifted,shiftDepth))shifted=centre;
    ivec2 size=textureSize(tex11,0);
    if(any(lessThanEqual(size,ivec2(0)))||any(notEqual(size,textureSize(tex12,0))))return false;
    vec2 pixels=(shifted-centre)*vec2(size);
    float reach=length(pixels);
    if(!(!isnan(reach)&&!isinf(reach)))return false;
    // A fixed 32px bound avoids extreme grazing excursions. One shifted
    // fetch and one undistorted fallback at most; no iterative screen ray.
    shifted=centre+(shifted-centre)*min(1.0,32.0/max(reach,1e-6));
    vec3 background;
    float guard=max(baseDepth,exitDepth);
    if(!macroSlabBackground(shifted,size,depthConvention.x,guard,background)&&
       !macroSlabBackground(centre,size,depthConvention.x,guard,background))return false;
    float f=macroSlabFresnel(layer.x,ci),pass=1.0-f;
    transmitted=max(background,vec3(0.0))*pass*pass*exp(-absorption*path);
    return (!any(isnan(transmitted))&&!any(isinf(transmitted)));
}
)GLSL";
// The slab Metal text is not an input to GLSL generation.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kSlabMsl="";
#else
inline constexpr const char* kSlabMsl=R"MSL(
struct MacroSlabU {float4 layer,absorption;};
float macroSlabFresnel(float ior,float cosine){
    if(ior==1.0f)return 0.0f;
    float ci=clamp(cosine,0.0f,1.0f);
    if(ci<=0.0f)return 1.0f;
    float ct=sqrt(max(0.0f,1.0f-(1.0f-ci*ci)/(ior*ior)));
    float rs=(ci-ior*ct)/(ci+ior*ct),rp=(ior*ci-ct)/(ior*ci+ct);
    return clamp(0.5f*(rs*rs+rp*rp),0.0f,1.0f);
}
bool macroSlabProject(float4x4 vp,float3 p,float3 depthConvention,thread float2& uv,thread float& depth){
    float4 clip=vp*float4(p,1.0f);
    if(!all(isfinite(clip))||!(clip.w>0.0f))return false;
    uv=clip.xy/clip.w*0.5f+0.5f;
    depth=clip.z/clip.w*depthConvention.y+depthConvention.z;
    return all(isfinite(uv))&&isfinite(depth)&&depth>=0.0f&&depth<1.0f;
}
// Read depth and HDR from the SAME pixel. Reject off-screen and any
// opaque sample in front of the virtual back interface of the slab.
bool macroSlabBackground(texture2d<float> sceneColor,sampler colorSampler,depth2d<float> sceneDepth,sampler depthSampler,float2 uv,int2 size,float flip,float exitDepth,thread float3& background){
    if(!all(isfinite(uv))||any(uv<float2(0.0f))||any(uv>=float2(1.0f)))return false;
    if(flip>0.5f)uv.y=1.0f-uv.y;
    int2 index=clamp(int2(floor(uv*float2(size))),int2(0),size-int2(1));
    float2 centre=(float2(index)+0.5f)/float2(size);
    float depth=sceneDepth.sample(depthSampler,centre);
    if(!isfinite(depth)||depth>1.0f||!(depth>exitDepth+0.000001f))return false;
    background=sceneColor.sample(colorSampler,centre).rgb;
    return all(isfinite(background));
}
bool macroSlabTransmission(texture2d<float> sceneColor,sampler colorSampler,depth2d<float> sceneDepth,sampler depthSampler,float4x4 vp,float3 depthConvention,float3 position,float3 normal,float3 incident,
        float4 layer,float3 absorption,thread float3& transmitted){
    transmitted=float3(0.0f);
    float ci=-dot(incident,normal);
    if(!(ci>=0.05f)||!all(isfinite(position))||!all(isfinite(normal))||!all(isfinite(incident)))return false;
    ci=min(ci,1.0f);
    float eta=1.0f/layer.x;
    float ct=sqrt(max(0.0f,1.0f-eta*eta*(1.0f-ci*ci)));
    if(!(ct>0.0f))return false;
    float path=layer.y/ct;
    float3 inside=incident*eta+normal*(eta*ci-ct);
    float3 exitOffset=inside*path,offset=exitOffset-incident*(layer.y/ci);
    float2 centre,shifted,exitUv;float baseDepth,shiftDepth,exitDepth;
    if(!macroSlabProject(vp,position,depthConvention,centre,baseDepth)||
       !macroSlabProject(vp,position+exitOffset,depthConvention,exitUv,exitDepth))return false;
    if(!macroSlabProject(vp,position+offset,depthConvention,shifted,shiftDepth))shifted=centre;
    int2 size=int2(sceneColor.get_width(),sceneColor.get_height());
    if(any(size<=int2(0))||any(size!=int2(sceneDepth.get_width(),sceneDepth.get_height())))return false;
    float2 pixels=(shifted-centre)*float2(size);
    float reach=length(pixels);
    if(!isfinite(reach))return false;
    // A fixed 32px bound avoids extreme grazing excursions. One shifted
    // fetch and one undistorted fallback at most; no iterative screen ray.
    shifted=centre+(shifted-centre)*min(1.0f,32.0f/max(reach,1e-6f));
    float3 background;
    float guard=max(baseDepth,exitDepth);
    if(!macroSlabBackground(sceneColor,colorSampler,sceneDepth,depthSampler,shifted,size,depthConvention.x,guard,background)&&
       !macroSlabBackground(sceneColor,colorSampler,sceneDepth,depthSampler,centre,size,depthConvention.x,guard,background))return false;
    float f=macroSlabFresnel(layer.x,ci),pass=1.0f-f;
    transmitted=max(background,float3(0.0f))*pass*pass*exp(-absorption*path);
    return all(isfinite(transmitted));
}
)MSL";
#endif

inline bool injectSlabTransmissionShaders(std::string& fs,std::string& msl,bool buildMsl){
#if defined(__EMSCRIPTEN__)
    if(buildMsl)return false; // Fail closed without modifying either source.
#endif
    if(fs.find("macroSlabTransmission")!=std::string::npos||(buildMsl&&msl.find("macroSlabTransmission")!=std::string::npos))return false;
    std::string g=fs,m;
    if(buildMsl)m=msl;
    if(!replaceAppearanceAnchor(g,"void main() {",std::string(kSlabGlsl)+"\nvoid main() {")||
       (buildMsl && !replaceAppearanceAnchor(m,"fragment float4 fs_main(",std::string(kSlabMsl)+"\nfragment float4 fs_main("))||
       (buildMsl && !replaceAppearanceAnchor(m,"constant LightU& lu [[buffer(6)]],",
           "constant LightU& lu [[buffer(6)]],\n                        constant MacroSlabU& macroSlab [[buffer(7)]],")))return false;
    // The lit path is a scoped block. Copy its values out before the block
    // closes; unlit sub-materials never set macroSlabLit, so no slab there.
    const std::string glDecl=R"GLSL(
#if AIVERSE_HDR && AIVERSE_Q > 0
    bool macroSlabLit=false;vec3 macroSlabV,macroSlabL,macroSlabH,macroSlabSun,macroSlabEnv,macroSlabDs;
    float macroSlabNdl,macroSlabD,macroSlabVis,macroSlabSh,macroSlabGiOcc;vec2 macroSlabAB;
#endif
    vec3 col;
)GLSL";
    const std::string mlDecl=buildMsl?R"MSL(
#if AIVERSE_HDR && AIVERSE_Q > 0
    bool macroSlabLit=false;float3 macroSlabV,macroSlabL,macroSlabH,macroSlabSun,macroSlabEnv,macroSlabDs;
    float macroSlabNdl,macroSlabD,macroSlabVis,macroSlabSh,macroSlabGiOcc;float2 macroSlabAB;
#endif
    float3 col;
)MSL":"";
    const std::string capture=R"(#if AIVERSE_HDR && AIVERSE_Q > 0
    macroSlabLit=true;macroSlabV=V;macroSlabL=L;macroSlabH=H;macroSlabSun=sun;macroSlabEnv=env;macroSlabDs=ds;
    macroSlabNdl=ndl;macroSlabD=D;macroSlabVis=vis;macroSlabSh=sh;macroSlabGiOcc=giOcc;macroSlabAB=AB;
#endif
    } // lit material
)";
    if(!replaceAppearanceAnchor(g,"\n    vec3 col;\n",glDecl)||
       (buildMsl && !replaceAppearanceAnchor(m,"\n    float3 col;\n",mlDecl))||
       !replaceAppearanceAnchor(g,"    } // lit material\n",capture)||
       (buildMsl && !replaceAppearanceAnchor(m,"    } // lit material\n",capture)))return false;
    // Background was already rendered/fogged in linear HDR. Do not apply
    // the foreground's fog or tonemap to it a second time. Reuse the
    // existing direct GGX and environment approximation for reflection.
    const std::string gl=R"GLSL(
#if AIVERSE_HDR && AIVERSE_Q > 0
    if(macroSlabLit&&gl_FrontFacing&&macro_slabLayer.z>0.0&&metallic<1.0){
        vec3 transmitted;
        vec3 incident=macro_slabLayer.w>0.5?normalize(u_trace2.xyz):-macroSlabV;
        if(macroSlabTransmission(u_viewProj,u_shadow.xyz,v_wpos,n,incident,
            macro_slabLayer,macro_slabAbsorption.rgb,transmitted)){
            float f0=macroSlabFresnel(macro_slabLayer.x,1.0);
            float f=macroSlabNdl>0.0?macroSlabFresnel(macro_slabLayer.x,max(dot(macroSlabL,macroSlabH),0.0)):0.0;
            vec3 reflected=macroSlabSun*(macroSlabD*macroSlabVis*f*macroSlabNdl*3.14159265)*macroSlabSh+
                macroSlabEnv*max(f0*macroSlabAB.x+macroSlabAB.y*clamp(f0/0.04,0.0,1.0),0.0)*ao*macroSlabGiOcc+macroSlabDs*f0;
            reflected=max(reflected,vec3(0.0))*exp(-dist*u_fog.w);
            if(!any(isnan(reflected))&&!any(isinf(reflected)))
                col=mix(col,transmitted+reflected,macro_slabLayer.z*(1.0-metallic));
        }
    }
#endif
)GLSL";
    const std::string ml=buildMsl?R"MSL(
#if AIVERSE_HDR && AIVERSE_Q > 0
    if(macroSlabLit&&frontFacing&&macroSlab.layer.z>0.0f&&metallic<1.0f){
        float3 transmitted;
        float3 incident=macroSlab.layer.w>0.5f?normalize(f.trace2.xyz):-macroSlabV;
        if(macroSlabTransmission(tex11,s11,tex12,s12,f.viewProj,f.shadow.xyz,in.wpos,n,incident,
            macroSlab.layer,macroSlab.absorption.rgb,transmitted)){
            float f0=macroSlabFresnel(macroSlab.layer.x,1.0f);
            float Fslab=macroSlabNdl>0.0f?macroSlabFresnel(macroSlab.layer.x,max(dot(macroSlabL,macroSlabH),0.0f)):0.0f;
            float3 reflected=macroSlabSun*(macroSlabD*macroSlabVis*Fslab*macroSlabNdl*3.14159265f)*macroSlabSh+
                macroSlabEnv*max(f0*macroSlabAB.x+macroSlabAB.y*clamp(f0/0.04f,0.0f,1.0f),0.0f)*ao*macroSlabGiOcc+macroSlabDs*f0;
            reflected=max(reflected,float3(0.0f))*exp(-dist*f.fog.w);
            if(all(isfinite(reflected)))
                col=mix(col,transmitted+reflected,macroSlab.layer.z*(1.0f-metallic));
        }
    }
#endif
)MSL":"";
    if(!replaceAppearanceAnchor(g,"    col = rtsToneScene(col, u_skyColor.w > 0.5);",
           "    col = rtsToneScene(col, u_skyColor.w > 0.5);"+gl)||
       (buildMsl && !replaceAppearanceAnchor(m,"    col = rtsToneScene(col, f.skyColor.w > 0.5);",
           "    col = rtsToneScene(col, f.skyColor.w > 0.5);"+ml)))return false;
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}
inline bool injectSlabTransmissionShaders(std::string& fs,std::string& msl){
    return injectSlabTransmissionShaders(fs,msl,true);
}
inline bool injectSlabTransmissionGlsl(std::string& fs){
    std::string unused;
    return injectSlabTransmissionShaders(fs,unused,false);
}
} // namespace aiverse::render::macro
