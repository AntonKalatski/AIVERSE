// World-space dense volume HDR contribution; same integration body on both backends.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include <string>
#include "SpectraFunctionalRenderShaders.h"
namespace aiverse::spectra::volume::render_shaders {
// WebGL has no compute backend; do not materialize GPU-only sources.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kBody="";
inline const std::string kMetalSource{},kGLSLSource{};
inline std::string functionalVariant(std::string,bool,bool=false){return {};}
inline const std::string kFunctionalMetalSource{},kFunctionalGLSLSource{};
inline const std::string kBatchMetalSource{},kBatchGLSLSource{};
inline const std::string kHybridMetalSource{},kHybridGLSLSource{};
#else
inline constexpr const char* kBody=R"VOL(
struct MediumField {float4 optical;float scatter;};
#if !defined(FUNCTIONAL_VOLUME)
uint indexOf(int3 p,int n){return uint((p.z*n+p.y)*n+p.x);}
float2 at(int3 p,int n FIELD_ARG){
    uint i=indexOf(p,n);
    return solid[i]!=0u?float2(0.0f):cells[i].fields.xy;
}
float4 gasAt(float3 p,float4 domain,int n FIELD_ARG){
    float3 q=(p-domain.xyz)/domain.w;
    if(OUTSIDE(q,n))return float4(0.0f);
    q=clamp(q-float3(0.5f),float3(0.0f),float3(float(n-1)));
    int3 b=min(int3(q),int3(n-2));float3 f=q-float3(b);
    float2 a=mix(at(b,n FIELD_PASS),at(b+int3(1,0,0),n FIELD_PASS),f.x);
    float2 c=mix(at(b+int3(0,1,0),n FIELD_PASS),at(b+int3(1,1,0),n FIELD_PASS),f.x);
    float2 d=mix(at(b+int3(0,0,1),n FIELD_PASS),at(b+int3(1,0,1),n FIELD_PASS),f.x);
    float2 e=mix(at(b+int3(0,1,1),n FIELD_PASS),at(b+int3(1,1,1),n FIELD_PASS),f.x);
    return float4(mix(mix(a,c,f.y),mix(d,e,f.y),f.z),0.0f,0.0f);
}
#endif
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
MediumField functionalAt(float3 p,float3 maskPos FIELD_ARG);
#endif
#ifdef HYBRID_VOLUME
float3 velocityCell(int3 p,int n FIELD_ARG){
    uint i=indexOf(p,n);
    return solid[i]!=0u?float3(0.0f):cells[i].velocity.xyz;
}
float3 gasVelocityAt(float3 p,float4 domain,int n FIELD_ARG){
    float3 q=(p-domain.xyz)/domain.w;
    if(OUTSIDE(q,n))return float3(0.0f);
    q=clamp(q-float3(0.5f),float3(0.0f),float3(float(n-1)));
    int3 b=min(int3(q),int3(n-2));float3 f=q-float3(b);
    float3 a=mix(velocityCell(b,n FIELD_PASS),velocityCell(b+int3(1,0,0),n FIELD_PASS),f.x);
    float3 c=mix(velocityCell(b+int3(0,1,0),n FIELD_PASS),velocityCell(b+int3(1,1,0),n FIELD_PASS),f.x);
    float3 d=mix(velocityCell(b+int3(0,0,1),n FIELD_PASS),velocityCell(b+int3(1,0,1),n FIELD_PASS),f.x);
    float3 e=mix(velocityCell(b+int3(0,1,1),n FIELD_PASS),velocityCell(b+int3(1,1,1),n FIELD_PASS),f.x);
    return mix(mix(a,c,f.y),mix(d,e,f.y),f.z);
}
float flameDetailFactor(float3 p);
MediumField fieldAt(float3 p,float4 domain,int n FIELD_ARG){
    float4 gd=PART_DATA[2],weights=PART_DATA[3],controls=PART_DATA[4],fire=PART_DATA[5];
    float4 gas=gasAt(p,gd,int(weights.x) FIELD_PASS);
    // Analytic emission can be restricted to the currently hot simulated gas.
    // The grid remains the source of authority; no writeback into the solver.
    float gate=mix(1.0f,smoothstep(0.0f,max(0.001f,controls.w),max(0.0f,gas.y-controls.z)),controls.y);
    float4 flow=PART_DATA[6];
    MediumField fn;fn.optical=float4(0.0f);fn.scatter=0.0f;
    if(PART_DATA[0].x>0.0f&&gate>0.0f&&(weights.w>0.0f||controls.x>0.0f)){
        float3 offset=float3(0.0f);
        if(flow.x>0.0f&&flow.y>0.0f){
            offset=gasVelocityAt(p,gd,int(weights.x) FIELD_PASS)*flow.x;
            offset*=min(1.0f,flow.y/max(1e-6f,length(offset)));
        }
        // Visual backtrace only, not a time-integrated velocity solution.
        fn=functionalAt(p-offset,p FIELD_PASS);
    }
    float heat=max(0.0f,gas.y-controls.z)*fire.w;
    heat=heat>0.0f&&weights.z>0.0f?heat*flameDetailFactor(p):0.0f;
    MediumField result;
    result.optical=float4(gas.x*weights.y+fn.optical.x*weights.w*gate,
                  fire.xyz*(heat*weights.z)+fn.optical.yzw*(controls.x*gate));
    result.scatter=gas.x*weights.y+fn.scatter*weights.w*gate;
    return result;
}
#elif defined(FUNCTIONAL_VOLUME)
MediumField fieldAt(float3 p,float4 domain,int n FIELD_ARG){return functionalAt(p,p FIELD_PASS);}
#else
MediumField fieldAt(float3 p,float4 domain,int n FIELD_ARG){MediumField r;r.optical=gasAt(p,domain,n FIELD_PASS);r.scatter=r.optical.x;return r;}
#endif
float3 volumeUpper(float4 domain,int n FIELD_ARG){
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
    return domain.xyz+PART_DATA[1].yzw;
#else
    return domain.xyz+float3(domain.w*float(n));
#endif
}
float2 intersectBox(float3 eye,float3 dir,float3 lo,float3 hi,float cap){
    float a=0.0f,b=cap;
    for(int k=0;k<3;++k){
        if(dir[k]==0.0f){if(eye[k]<lo[k]||eye[k]>hi[k])return float2(1.0f,-1.0f);}
        else{
            float x=(lo[k]-eye[k])/dir[k],y=(hi[k]-eye[k])/dir[k];
            a=max(a,min(x,y));b=min(b,max(x,y));
        }
    }
    return float2(a,b);
}
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
uint rayBinMask(float2 interval,float2 hit){
    if(interval.y<=interval.x||hit.y<=hit.x)return 0u;
    float scale=16.0f/(hit.y-hit.x);
    uint first=uint(clamp(floor((interval.x-hit.x)*scale),0.0f,15.0f));
    uint last=uint(clamp(floor((interval.y-hit.x)*scale),0.0f,15.0f));
    return ((1u<<(last+1u))-1u)&~((1u<<first)-1u);
}
// Two masks, bounded scans; no per-pixel sort, arrays or voxel payload.
// Kernel locals never reuse a resource parameter name (parts/masks/cells/solid):
// MSL rejects a local that redeclares a kernel parameter, GLSL silently shadows it.
uint2 rayOccupancy(float3 eye,float3 dir,float2 hit FIELD_ARG){
    uint occupied=0u,hot=0u;
#ifdef BATCH_VOLUME
    // Coarse effect boxes are conservative even for independent time/LOD.
    for(uint i=0u;i<uint(PART_DATA[0].x);++i){
        uint row=2u+3u*i;
        float2 h=intersectBox(eye,dir,PART_DATA[row].xyz,PART_DATA[row+1u].xyz,hit.y);
        h.x=max(h.x,hit.x);
        uint mask=rayBinMask(h,hit);occupied|=mask;
        if(PART_DATA[row+2u].x>0.0f)hot|=mask;
    }
#else
    float4 frame=PART_DATA[TRANSPORT_BASE],flow=PART_DATA[TRANSPORT_BASE+1u];
    float pad=PART_DATA[1].x>0.0f?flow.x*frame.w:0.0f;
    float3 padding=float3(pad,0.0f,pad);
#ifdef HYBRID_VOLUME
    float4 gd=PART_DATA[2],weights=PART_DATA[3],controls=PART_DATA[4],backtrace=PART_DATA[6];
    padding+=float3(backtrace.x>0.0f?backtrace.y:0.0f);
    if(weights.y>0.0f||weights.z>0.0f){
        float2 gasHit=intersectBox(eye,dir,gd.xyz,gd.xyz+float3(gd.w*weights.x),hit.y);
        gasHit.x=max(gasHit.x,hit.x);
        uint mask=rayBinMask(gasHit,hit);occupied|=mask;
        if(weights.z>0.0f)hot|=mask;
    }
#endif
    for(uint i=0u;i<uint(PART_DATA[0].x);++i){
        uint b=PART_BASE+i*8u;
        float4 c=PART_DATA[b],r=PART_DATA[b+1u],o=PART_DATA[b+2u],e=PART_DATA[b+3u],flags=PART_DATA[b+7u];
        bool luminous=(o.z>0.0f&&o.w>0.0f)||max(max(e.x,e.y),e.z)>0.0f;
        if(!luminous&&o.x<=0.0f)continue;
        float3 extent=r.xyz*float3(flags.y,1.0f,flags.z)+padding;
        float2 h=intersectBox(eye,dir,c.xyz-extent,c.xyz+extent,hit.y);h.x=max(h.x,hit.x);
        uint mask=rayBinMask(h,hit);occupied|=mask;if(luminous)hot|=mask;
    }
#endif
    return uint2(occupied,hot);
}
uint rayWeight(uint2 rayMasks,uint bin,uint hotWeight){
    uint bit=1u<<bin;
    return (rayMasks.x&bit)==0u?0u:((rayMasks.y&bit)!=0u?hotWeight:1u);
}
#endif
float phase(float cosine,float g){
    float v=max(0.001f,1.0f+g*g-2.0f*g*cosine);
    return (1.0f-g*g)/(12.5663706f*v*sqrt(v));
}
float volumeLightVisibility(float trans,float fill){
    float t=clamp(trans,0.0f,1.0f);
    return mix(t,sqrt(sqrt(t)),fill);
}
float volumeHash(float3 q){
    float v=sin(dot(q,float3(12.9898f,78.233f,37.719f)))*43758.5453f;
    return fract(v);
}
float volumeNoise(float3 p){
    float3 b=floor(p),f=p-b;
    f=f*f*(3.0f-2.0f*f);
    float a=mix(mix(volumeHash(b),volumeHash(b+float3(1,0,0)),f.x),
                mix(volumeHash(b+float3(0,1,0)),volumeHash(b+float3(1,1,0)),f.x),f.y);
    float c=mix(mix(volumeHash(b+float3(0,0,1)),volumeHash(b+float3(1,0,1)),f.x),
                mix(volumeHash(b+float3(0,1,1)),volumeHash(b+float3(1,1,1)),f.x),f.y);
    return mix(a,c,f.z);
}
float smokeDetailFactor(float3 p,float strength){
    if(strength<=0.0f)return 1.0f;
    float low=volumeNoise(p*0.95f),high=volumeNoise(p*3.1f);
    return max(0.025f,1.0f+strength*((low-0.5f)*4.4f+(high-0.5f)*1.3f));
}
float flameDetailFactor(float3 p){
    float low=volumeNoise(p*2.3f),high=volumeNoise(p*6.1f);
    return clamp((low*0.7f+high*0.3f-0.26f)*2.15f,0.0f,1.0f);
}
float emberSample(float3 p){return volumeHash(floor(p*8.0f));}
float shadow(float3 p,float3 dir,float reach,float4 domain,int n,uint steps,float extinction,float detail,float3 detailOffset FIELD_ARG){
    if(steps==0u||reach<=0.0f)return 1.0f;
    float2 hit=intersectBox(p,dir,domain.xyz,volumeUpper(domain,n FIELD_PASS),reach);
    if(hit.y<=hit.x)return 1.0f;
    float ds=(hit.y-hit.x)/float(steps),tau=0.0f;
    for(uint i=0u;i<steps;++i){
        float3 samplePos=p+dir*(hit.x+(float(i)+0.5f)*ds);
        float density=fieldAt(samplePos,domain,n FIELD_PASS).optical.x;
        if(density>0.0f)tau+=density*smokeDetailFactor(samplePos-detailOffset,detail)*extinction*ds;
        if(tau>12.0f)break;
    }
    return exp(-tau);
}
// Integrate the low-frequency gas field at receiver resolution. Sparse
// self-shadow samples would print separate slices of the plume onto the floor.
float receiverVisibility(float3 p,float3 dir,float reach,float4 domain,int n,uint quality,
                         float extinction,float detail,float3 offset FIELD_ARG){
    float2 hit=intersectBox(p,dir,domain.xyz,volumeUpper(domain,n FIELD_PASS),reach);
    if(hit.y<=hit.x)return 1.0f;
    float segment=hit.y-hit.x;
    uint count=uint(clamp(ceil(segment/domain.w),1.0f,float(quality*16u)));
    float ds=segment/float(count);
    float3 axis=abs(dir.y)<0.9f?float3(0,1,0):float3(1,0,0);
    float3 side=normalize(cross(dir,axis)),up=cross(side,dir);
    float tau=0.0f;
    for(uint i=0u;i<count;++i){
        float t=hit.x+(float(i)+0.5f)*ds;
        // Four symmetric taps approximate a growing light footprint.
        float radius=domain.w*0.35f+t*0.045f;
        float3 q=p+dir*t;
        float density=0.25f*(fieldAt(q+side*radius,domain,n FIELD_PASS).optical.x+
                             fieldAt(q-side*radius,domain,n FIELD_PASS).optical.x+
                             fieldAt(q+up*radius,domain,n FIELD_PASS).optical.x+
                             fieldAt(q-up*radius,domain,n FIELD_PASS).optical.x);
        if(density>0.0f)tau+=density*extinction*ds*smokeDetailFactor(q-offset,detail*0.25f);
        if(tau>10.0f)break;
    }
    return exp(-tau);
}
KERNEL_BEGIN
    if(id.x>=u.meta.x||id.y>=u.meta.y)return;
    float4 background=READ_COLOR(id);
    float depth=READ_DEPTH(id);
    if(!(depth>=0.0f&&depth<=1.0f)){WRITE_COLOR(id,background);return;}
    float2 screen=(float2(id)+float2(0.5f))/float2(u.meta.xy);
    if(u.camera.x>0.5f)screen.y=1.0f-screen.y;
    float2 ndc=screen*2.0f-1.0f;
    float4 nearH=u.invVP*float4(ndc,1.0f-u.camera.y,1.0f);
    float4 farH=u.invVP*float4(ndc,min(depth,0.99999f)*u.camera.y+1.0f-u.camera.y,1.0f);
    if(abs(nearH.w)<1e-8f||abs(farH.w)<1e-8f){WRITE_COLOR(id,background);return;}
    float3 eye=nearH.xyz/nearH.w,end=farH.xyz/farH.w;
    float reach=length(end-eye);
    if(!(reach>1e-6f)){WRITE_COLOR(id,background);return;}
    float3 dir=(end-eye)/reach;
    reach=depth<0.99999f?min(reach,u.camera.z):u.camera.z;
    int n=int(u.meta.z);
    if(depth<0.99999f&&u.sun.w>0.0f&&u.limits.x>0.0f){
        float visibility=receiverVisibility(end,u.sun.xyz,u.controls.z,u.domain,n,uint(u.limits.x),u.smoke.w,u.limits.z,u.detailOffset.xyz FIELD_PASS);
        float directShare=u.sun.w/(1.0f+u.controls.y+u.sun.w);
        background.rgb*=1.0f-directShare*(1.0f-visibility);
    }
#ifdef BATCH_VOLUME
    uint candidates=255u;
    uint tileBase=uint(PART_DATA[0].w);
    if(tileBase!=0u){
        uint x=uint(clamp(floor(screen.x*16.0f),0.0f,15.0f));
        uint y=uint(clamp(floor(screen.y*16.0f),0.0f,15.0f));
        uint tile=x+16u*y;
        candidates=uint(PART_DATA[tileBase+tile/4u][tile%4u]);
    }
    // Receiver shadowing above is deliberately preserved on empty tiles.
    if(candidates==0u){WRITE_COLOR(id,background);return;}
#endif
    float2 hit=intersectBox(eye,dir,u.domain.xyz,volumeUpper(u.domain,n FIELD_PASS),reach);
    if(hit.y<=hit.x){WRITE_COLOR(id,background);return;}
    float stepLength=u.domain.w*0.5f;
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
    // Feature scale is a sampling hint. The authored quality cap always wins.
    stepLength=max(0.000001f,u.detailOffset.w*0.5f);
#endif
    uint steps=uint(clamp(ceil((hit.y-hit.x)/stepLength),1.0f,float(u.meta.w)));
    float ds=(hit.y-hit.x)/float(steps),trans=1.0f;
    float jitter=(volumeHash(float3(float(id.x),float(id.y),0.0f))-0.5f)*0.7f;
    float3 radiance=float3(0.0f);
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
    bool adaptive=u.controls.x>=1.0f;
    uint2 rayMasks=uint2(0u);uint hotWeight=uint(clamp(u.controls.x,1.0f,8.0f));
    uint runs=0u,total=0u,prefix=0u,previous=0u,bin=0u,left=0u,runSteps=0u;
    float runStart=hit.x,runDs=ds;
    if(adaptive){
        rayMasks=rayOccupancy(eye,dir,hit FIELD_PASS);
        if(rayMasks.x==0u){WRITE_COLOR(id,background);return;}
        uint last=0u;
        for(uint k=0u;k<16u;++k){uint w=rayWeight(rayMasks,k,hotWeight);total+=w;if(w>0u&&w!=last)++runs;last=w;}
        adaptive=runs>0u&&runs<=steps;
    }
#endif
    for(uint i=0u;i<steps&&trans>0.0001f;++i){
        float sampleT=hit.x+(float(i)+0.5f+jitter)*ds;
        float sampleDs=ds;
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
        if(adaptive){
            if(left==0u){
                while(bin<16u&&rayWeight(rayMasks,bin,hotWeight)==0u)++bin;
                if(bin>=16u)break;
                uint start=bin,w=rayWeight(rayMasks,bin,hotWeight);
                do{++bin;}while(bin<16u&&rayWeight(rayMasks,bin,hotWeight)==w);
                prefix+=(bin-start)*w;
                uint cumulative=(steps-runs)*prefix/total;
                runSteps=1u+cumulative-previous;previous=cumulative;left=runSteps;
                float cell=(hit.y-hit.x)/16.0f;
                runStart=hit.x+cell*float(start);
                float runEnd=bin==16u?hit.y:hit.x+cell*float(bin);
                runDs=(runEnd-runStart)/float(runSteps);
            }
            sampleT=runStart+(float(runSteps-left)+0.5f+jitter)*runDs;
            sampleDs=runDs;--left;
        }
#endif
        float3 p=eye+dir*sampleT;
#ifdef BATCH_VOLUME
        MediumField medium=functionalBatchMasked(p,p,candidates FIELD_PASS);
#else
        MediumField medium=fieldAt(p,u.domain,n FIELD_PASS);
#endif
        float4 field=medium.optical;
        float sigma=max(0.0f,field.x)*u.smoke.w*smokeDetailFactor(p-u.detailOffset.xyz,u.limits.z);
#if defined(FUNCTIONAL_VOLUME) || defined(HYBRID_VOLUME)
        float3 emitted=field.yzw;
        if(sigma<=0.0f&&max(max(emitted.x,emitted.y),emitted.z)<=0.0f)continue;
#else
        float heat=max(0.0f,field.y-u.controls.x)*u.fire.w*flameDetailFactor(p);
        float3 emitted=u.fire.xyz*heat;
        if(sigma<=0.0f&&heat<=0.0f)continue;
#endif
        float tr=exp(-sigma*sampleDs),opacity=1.0f-tr;
        float scatterRatio=field.x>0.0f?clamp(medium.scatter/field.x,0.0f,1.0f):0.0f;
        float integral=sigma>1e-5f?opacity/sigma:sampleDs;
        float3 incident=float3(u.controls.y);
        if(sigma>0.0f&&u.sun.w>0.0f){
            float atten=shadow(p,u.sun.xyz,u.controls.z,u.domain,n,uint(u.limits.x),u.smoke.w,u.limits.z,u.detailOffset.xyz FIELD_PASS);
            incident+=u.sunColor.xyz*(u.sun.w*phase(dot(dir,u.sun.xyz),u.controls.w)*volumeLightVisibility(atten,u.camera.w));
        }
        if(sigma>0.0f)for(uint l=0u;l<uint(u.limits.y);++l){
            float3 delta=u.pointPos[l].xyz-p;float dist=length(delta),radius=u.pointPos[l].w;
            if(dist<=1e-5f||dist>=radius)continue;
            float3 lightDir=delta/dist;
            float falloff=1.0f-dist/radius;falloff=falloff*falloff/(1.0f+dist*dist);
            float atten=shadow(p,lightDir,dist,u.domain,n,uint(u.limits.x),u.smoke.w,u.limits.z,u.detailOffset.xyz FIELD_PASS);
            incident+=u.pointColor[l].xyz*(u.pointColor[l].w*falloff*phase(dot(dir,lightDir),u.controls.w)*volumeLightVisibility(atten,u.camera.w));
        }
        uint emberBits=uint(u.sunColor.w+0.5f);
        float3 emberTint=float3(float(emberBits&255u),float((emberBits>>8u)&255u),float((emberBits>>16u)&255u))*(1.0f/255.0f);
        float ember=max(0.0f,emberSample(p)-0.999f)*1000.0f*u.limits.w*min(1.0f,max(0.0f,field.x))*sampleDs;
        radiance+=trans*(u.smoke.xyz*incident*(opacity*scatterRatio)+emitted*integral+float3(8.0f,1.4f,0.15f)*emberTint*ember);
        trans*=tr;
    }
    WRITE_COLOR(id,float4(clamp(background.rgb*trans+radiance,float3(0.0f),float3(65504.0f)),background.a));
}
)VOL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline const std::string kMetalSource{};
#else
inline const std::string kMetalSource=std::string(R"MSL(#include <metal_stdlib>
using namespace metal;
struct Cell {float4 velocity;float4 fields;};
struct Uniforms {float4x4 invVP;uint4 meta;float4 domain,camera,smoke,fire,controls,sun,sunColor,limits,detailOffset;float4 pointPos[4],pointColor[4];};
#define FIELD_ARG ,device const Cell* cells,device const uint* solid
#define FIELD_PASS ,cells,solid
#define OUTSIDE(q,n) (any((q)<float3(0.0f))||any((q)>=float3(float(n))))
#define READ_COLOR(p) scene.read(p)
#define READ_DEPTH(p) depthTex.read(p)
#define WRITE_COLOR(p,c) target.write(c,p)
#define KERNEL_BEGIN kernel void cs_main(uint2 id [[thread_position_in_grid]],device const Cell* cells [[buffer(0)]],device const uint* solid [[buffer(1)]],constant Uniforms& u [[buffer(8)]],texture2d<float,access::write> target [[texture(0)]],texture2d<float,access::read> scene [[texture(1)]],depth2d<float,access::read> depthTex [[texture(2)]]) {
)MSL")+kBody;
#endif
inline const std::string kGLSLSource=std::string(R"GLSL(layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float4x4 mat4
#define int3 ivec3
#define uint4 uvec4
#define uint2 uvec2
struct Cell {float4 velocity;float4 fields;};
layout(rgba16f,set=0,binding=0) uniform writeonly image2D target;
layout(set=0,binding=5) uniform sampler2D scene;
layout(set=0,binding=6) uniform sampler2D depthTex;
layout(std430,set=0,binding=12) readonly buffer Cells {Cell cells[];};
layout(std430,set=0,binding=13) readonly buffer Mask {uint solid[];};
layout(std140,set=0,binding=16) uniform Uniforms {float4x4 invVP;uint4 meta;float4 domain,camera,smoke,fire,controls,sun,sunColor,limits,detailOffset;float4 pointPos[4],pointColor[4];} u;
#define FIELD_ARG
#define FIELD_PASS
#define OUTSIDE(q,n) (any(lessThan(q,float3(0.0f)))||any(greaterThanEqual(q,float3(float(n)))))
#define READ_COLOR(p) texelFetch(scene,ivec2(p),0)
#define READ_DEPTH(p) texelFetch(depthTex,ivec2(p),0).r
#define WRITE_COLOR(p,c) imageStore(target,ivec2(p),c)
#define KERNEL_BEGIN void main(){uvec2 id=gl_GlobalInvocationID.xy;
)GLSL")+kBody;
// Same ray marcher and resource slots; only the field source changes.
inline std::string functionalVariant(std::string source,bool metal,bool hybrid=false){
    const auto replace=[&](const std::string& before,const std::string& after){
        const auto pos=source.find(before);
        if(pos!=std::string::npos)source.replace(pos,before.size(),after);
    };
    if(hybrid){
        if(metal){
            replace("device const Cell* cells,device const uint* solid","device const Cell* cells,device const uint* solid,device const float4* parts,device const float4* masks");
            replace("#define FIELD_PASS ,cells,solid","#define FIELD_PASS ,cells,solid,parts,masks");
            replace("device const uint* solid [[buffer(1)]]","device const uint* solid [[buffer(1)]],device const float4* parts [[buffer(2)]],device const float4* masks [[buffer(3)]]");
        }else{
            replace("readonly buffer Mask {uint solid[];};","readonly buffer Mask {uint solid[];};\nlayout(std430,set=0,binding=14) readonly buffer Parts {float4 parts[];};\nlayout(std430,set=0,binding=15) readonly buffer Masks {float4 masks[];};");
        }
    }else if(metal){
        replace("device const Cell* cells,device const uint* solid","device const float4* cells,device const float4* solid");
        replace("device const Cell* cells [[buffer(0)]],device const uint* solid [[buffer(1)]]","device const float4* cells [[buffer(0)]],device const float4* solid [[buffer(1)]]");
    }else{
        replace("Cell cells[];","float4 cells[];");
        replace("uint solid[];","float4 solid[];");
    }
    const auto pos=source.find("float smokeDetailFactor(");
    if(pos!=std::string::npos)source.insert(pos,kFunctionalSampler);
    return std::string(hybrid?"#define HYBRID_VOLUME 1\n#define PART_DATA parts\n#define MASK_DATA masks\n#define TRANSPORT_BASE 7u\n#define PART_BASE 10u\n":"#define FUNCTIONAL_VOLUME 1\n#define PART_DATA cells\n#define MASK_DATA solid\n#define TRANSPORT_BASE 2u\n#define PART_BASE 5u\n")+source;
}
#if defined(__EMSCRIPTEN__)
inline const std::string kFunctionalMetalSource{};
#else
inline const std::string kFunctionalMetalSource=functionalVariant(kMetalSource,true);
#endif
inline const std::string kFunctionalGLSLSource=functionalVariant(kGLSLSource,false);
#if defined(__EMSCRIPTEN__)
inline const std::string kBatchMetalSource{};
#else
inline const std::string kBatchMetalSource=std::string("#define BATCH_VOLUME 1\n")+kFunctionalMetalSource;
#endif
inline const std::string kBatchGLSLSource=std::string("#define BATCH_VOLUME 1\n")+kFunctionalGLSLSource;
#if defined(__EMSCRIPTEN__)
inline const std::string kHybridMetalSource{};
#else
inline const std::string kHybridMetalSource=functionalVariant(kMetalSource,true,true);
#endif
inline const std::string kHybridGLSLSource=functionalVariant(kGLSLSource,false,true);
#endif
inline const char* const kMetal=kMetalSource.c_str();
inline const char* const kGLSL=kGLSLSource.c_str();
}
