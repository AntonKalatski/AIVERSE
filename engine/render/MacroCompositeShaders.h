#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"
// Shared positive-ray union of the existing continuous height and grain kernels.
#include "MacroReliefShaders.h"

namespace aiverse::render::macro {
AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kCompositeGlsl,
    R"GLSL(
bool macroAnchorHeight(highp sampler2D heightTex,vec2 uv,ivec2 size,float bound,out float height) {
    float encoding=bound<0.0?0.0:1.0;bound=abs(bound);
    vec2 lattice=uv*vec2(size);
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0)return false;
    if(encoding<0.5){
        // Admission requires a repeat-wrapped, linear authored UNORM8 image.
        height=(textureLod(heightTex,fract(uv),0.0).r*2.0-1.0)*bound;
        return !isnan(height)&&!isinf(height);
    }
    vec2 p=fract(uv)*vec2(size)-0.5,base=floor(p),f=p-base;
    ivec2 cell=ivec2(base);
    float h00=macroHeightTexel(heightTex,cell,size,bound,encoding);
    float h10=macroHeightTexel(heightTex,cell+ivec2(1,0),size,bound,encoding);
    float h01=macroHeightTexel(heightTex,cell+ivec2(0,1),size,bound,encoding);
    float h11=macroHeightTexel(heightTex,cell+ivec2(1,1),size,bound,encoding);
    height=clamp(mix(mix(h00,h10,f.x),mix(h01,h11,f.x),f.y),-bound,bound);
    return !isnan(height)&&!isinf(height);
}
MacroRayHit macroTraceComposite(vec3 position,vec3 normal,vec2 uv,
    vec3 dx,vec3 dy,vec2 ux,vec2 uy,vec3 eye,bool front,
    float baseDepth,mat4 viewProj,vec4 metric,uvec4 keys,vec4 grain,
    vec4 shape,vec4 view,vec3 sunDirection,float shadowStrength,highp sampler2D supportTex,vec2 normalOptions,float heightRange,highp sampler2D heightTex) {
    MacroRayHit substrate=macroTraceHeight(position,normal,uv,dx,dy,ux,uy,eye,front,
        baseDepth,viewProj,metric,vec4(shape.w<0.0?0.0:1.0,heightRange,0.0,abs(shape.w)),shape,view,grain.x,(keys.w&255u)==10u&&shape.w<0.0,keys.x,heightTex);
    if(!substrate.traceComplete)return substrate;
    return macroTraceGrains(position,normal,uv,dx,dy,ux,uy,eye,front,baseDepth,
        viewProj,metric,keys,grain,shape,view,sunDirection,shadowStrength,supportTex,normalOptions,heightTex,substrate,heightRange);
}
)GLSL");
// WebGL has no Metal backend; keep the source interface without its payload.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kCompositeMsl="";
#else
inline constexpr const char* kCompositeMsl=R"MSL(
bool macroAnchorHeight(texture2d<float> heightTex,float2 uv,int2 size,float bound,thread float& height) {
    float encoding=bound<0.0f?0.0f:1.0f;bound=abs(bound);
    float2 lattice=uv*float2(size);
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0f)return false;
    if(encoding<0.5f){
        // Authored red is linear UNORM8. A single level-zero filtered sample
        // reconstructs its bilinear anchor. Packed signed RG needs byte decode.
        constexpr sampler anchorSampler(coord::normalized,address::repeat,filter::linear);
        height=(heightTex.sample(anchorSampler,fract(uv),level(0.0f)).r*2.0f-1.0f)*bound;
        return isfinite(height);
    }
    float2 p=fract(uv)*float2(size)-0.5f,base=floor(p),f=p-base;
    int2 cell=int2(base);
    float h00=macroHeightTexel(heightTex,cell,size,bound,encoding);
    float h10=macroHeightTexel(heightTex,cell+int2(1,0),size,bound,encoding);
    float h01=macroHeightTexel(heightTex,cell+int2(0,1),size,bound,encoding);
    float h11=macroHeightTexel(heightTex,cell+int2(1,1),size,bound,encoding);
    height=clamp(mix(mix(h00,h10,f.x),mix(h01,h11,f.x),f.y),-bound,bound);
    return isfinite(height);
}
MacroRayHit macroTraceComposite(float3 position,float3 normal,float2 uv,
    float3 dx,float3 dy,float2 ux,float2 uy,float3 eye,bool front,
    float baseDepth,float4x4 viewProj,float4 metric,uint4 keys,float4 grain,
    float4 shape,float4 view,float3 sunDirection,float shadowStrength,texture2d<float> supportTex,sampler supportSampler,float2 normalOptions,float heightRange,texture2d<float> heightTex) {
    MacroRayHit substrate=macroTraceHeight(position,normal,uv,dx,dy,ux,uy,eye,front,
        baseDepth,viewProj,metric,float4(shape.w<0.0f?0.0f:1.0f,heightRange,0.0f,abs(shape.w)),shape,view,grain.x,(keys.w&255u)==10u&&shape.w<0.0,keys.x,heightTex);
    if(!substrate.traceComplete)return substrate;
    return macroTraceGrains(position,normal,uv,dx,dy,ux,uy,eye,front,baseDepth,
        viewProj,metric,keys,grain,shape,view,sunDirection,shadowStrength,supportTex,supportSampler,normalOptions,heightTex,substrate,heightRange);
}
)MSL";
#endif

// Reuse the calibrated pigment and tangent slopes below a chart texel.
// Integer rotations keep both bands periodic across repeated charts. The
// wider sample removes the large-scale pigment already in the substrate.
inline std::string sedimentFacetSource(bool metal) {
    std::string source=metal?R"MSL(
#define LOAM2 float2
#define LOAM3 float3
#define LOAM_SAMPLE(T,S,U,X,Y) T.sample(S,U,gradient2d(X,Y))
#define LOAM_KEYS macroAppearance.keys
#define LOAM_GAIN macroAppearance.detail.x
#define LOAM_TAN in.tan
)MSL":R"GLSL(
#define LOAM2 vec2
#define LOAM3 vec3
#define LOAM_SAMPLE(T,S,U,X,Y) textureGrad(T,U,X,Y)
#define LOAM_KEYS macro_keys
#define LOAM_GAIN macro_detail.x
#define LOAM_TAN v_tan
)GLSL";
    source+=R"SHADER(
    if((LOAM_KEYS.w&255u)==10u && ((LOAM_KEYS.y>>8u)&255u)==6u && LOAM_GAIN>0.0){
        float loamFootprint=max(length(macroUvDx),length(macroUvDy));
        float loamGain=LOAM_GAIN*(1.0-smoothstep(0.00035,0.0016,loamFootprint));
        if(loamGain>0.0){
            LOAM2 slope=LOAM2(0.0);
            float contrast=0.0;
            for(int band=0;band<2;++band){
                LOAM2 u=band==0?LOAM2(4.0,3.0):LOAM2(5.0,-12.0);
                LOAM2 v=LOAM2(-u.y,u.x);
                LOAM2 p=LOAM2(dot(u,macroHit.uv),dot(v,macroHit.uv));
                LOAM2 dx=LOAM2(dot(u,macroUvDx),dot(v,macroUvDx));
                LOAM2 dy=LOAM2(dot(u,macroUvDy),dot(v,macroUvDy));
                float weight=band==0?1.0:0.72*(1.0-smoothstep(0.00014,0.00055,loamFootprint));
                float tone=LOAM_SAMPLE(tex1,s1,p,dx,dy).r;
                float mean=LOAM_SAMPLE(tex1,s1,p,dx*6.0,dy*6.0).r;
                contrast+=weight*(tone-mean)/max(mean,0.035);
                LOAM2 xy=LOAM_SAMPLE(tex3,s3,p,dx,dy).xy*2.0-1.0;
                slope+=weight*(u*xy.x+v*xy.y)/length(u);
            }
            LOAM3 tangent=LOAM_TAN.xyz-shadowNormal*dot(shadowNormal,LOAM_TAN.xyz);
            tangent/=sqrt(max(dot(tangent,tangent),1e-8));
            LOAM3 offset=tangent*slope.x+cross(shadowNormal,tangent)*LOAM_TAN.w*slope.y;
            n=normalize(n+(offset-n*dot(n,offset))*(1.9*loamGain));
            base.rgb=clamp(base.rgb*exp2(loamGain*clamp(4.5*contrast,-2.2,2.7)),0.0,1.0);
        }
    }
#undef LOAM2
#undef LOAM3
#undef LOAM_SAMPLE
#undef LOAM_KEYS
#undef LOAM_GAIN
#undef LOAM_TAN
)SHADER";
    return source;
}

inline bool injectCompositeReliefShaders(std::string& fs,std::string& msl,bool buildMsl) {
#if defined(__EMSCRIPTEN__)
    if(buildMsl)return false; // Unsupported backend; do not mutate sources.
#endif
    std::string g=fs,m;
    if(buildMsl)m=msl;
    if(!injectAnalyticShaders(g,m,buildMsl))return false;
    // The existing analytic kernel has one bounded anchored permutation.
    // The regular grain and height-only permutations are unchanged.
    if(!replaceAppearanceAnchor(g,"struct MacroRayHit {","#define AIVERSE_MACRO_COMPOSITE 1\nstruct MacroRayHit {")||
       (buildMsl && !replaceAppearanceAnchor(m,"struct MacroRayHit {","#define AIVERSE_MACRO_COMPOSITE 1\nstruct MacroRayHit {"))||
       !replaceAppearanceAnchor(g,"void main() {",std::string(kHeightReliefGlsl)+kCompositeGlsl+"\nvoid main() {")||
       (buildMsl && !replaceAppearanceAnchor(m,"struct MacroAnalyticOut {",std::string(kHeightReliefMsl)+kCompositeMsl+"\nstruct MacroAnalyticOut {"))||
       (buildMsl && !replaceAppearanceAnchor(m,"constant MacroAppearanceU& macroAppearance [[buffer(7)]],",
           "constant MacroAppearanceU& macroAppearance [[buffer(7)]],\n#if !defined(AIVERSE_ICB_PBR)\n                        texture2d<float> tex13 [[texture(13)]],\n#endif\n"))||
       !replaceAppearanceAnchor(g,"MacroRayHit macroHit = macroTraceGrains(","MacroRayHit macroHit = macroTraceComposite(")||
       (buildMsl && !replaceAppearanceAnchor(m,"MacroRayHit macroHit = macroTraceGrains(","MacroRayHit macroHit = macroTraceComposite("))||
       !replaceAppearanceAnchor(g,"macro_metric,macro_keys,macro_grain,macro_shape,macro_view,u_sunDir.xyz,macro_pigment.z,tex3,vec2(m_pbr.z,mod(m_misc.w,64.0)>=32.0?1.0:0.0));",
           "macro_metric,macro_keys,macro_grain,macro_shape,macro_view,u_sunDir.xyz,macro_pigment.z,tex3,vec2(m_pbr.z,mod(m_misc.w,64.0)>=32.0?1.0:0.0),macro_pigment.w,tex13);")||
       (buildMsl && !replaceAppearanceAnchor(m,"macroAppearance.metric,macroAppearance.keys,\n        macroAppearance.grain,macroAppearance.shape,macroAppearance.view,f.sunDir.xyz,macroAppearance.pigment.z,tex3,s3,float2(m.pbr.z,fmod(m.misc.w,64.0f)>=32.0f?1.0f:0.0f));",
           "macroAppearance.metric,macroAppearance.keys,\n        macroAppearance.grain,macroAppearance.shape,macroAppearance.view,f.sunDir.xyz,macroAppearance.pigment.z,tex3,s3,float2(m.pbr.z,fmod(m.misc.w,64.0f)>=32.0f?1.0f:0.0f),macroAppearance.pigment.w,tex13);"))||
       !replaceAppearanceAnchor(g,"if(macroHit.hit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,v_tan,macroHit.supportTangent),macroHit.normal);",
           "if(macroHit.grainHit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,v_tan,macroHit.supportTangent),macroHit.normal);")||
       (buildMsl && !replaceAppearanceAnchor(m,"if(macroHit.hit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,in.tan,macroHit.supportTangent),macroHit.normal);",
           "if(macroHit.grainHit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,in.tan,macroHit.supportTangent),macroHit.normal);")))return false;
    constexpr auto glMetallic="    float metallic = PALETTE_PBR.x, rough = PALETTE_PBR.y, ao = 1.0;";
    constexpr auto msMetallic="    float metallic = m.pbr.x, rough = m.pbr.y, ao = 1.0;";
    if(!replaceAppearanceAnchor(g,glMetallic,sedimentFacetSource(false)+glMetallic)||
       (buildMsl && !replaceAppearanceAnchor(m,msMetallic,sedimentFacetSource(true)+msMetallic)))return false;
    // CPU ICB uses the ordinary model PBR argument table at buffer 8.
    // The direct texture declaration is excluded in that permutation.
    if(buildMsl)m.insert(0,"#define AIVERSE_MACRO_MDI_HEIGHT 1\n");
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}

inline bool injectCompositeReliefShaders(std::string& fs,std::string& msl) {
    return injectCompositeReliefShaders(fs,msl,true);
}
inline bool injectCompositeReliefGlsl(std::string& fs) {
    std::string unused;
    return injectCompositeReliefShaders(fs,unused,false);
}

} // namespace aiverse::render::macro
