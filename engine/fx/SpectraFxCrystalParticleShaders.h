#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include <string>
#include "../render/MacroCrystalShaders.h"

// Separate opt-in program; ordinary billboard shader/ABI is untouched.
// One shared indexed quad per particle instance; the resolved fragment
// analytically intersects the same normalized crystal solid as MACRO.
namespace aiverse::fx::gpu_render_shaders {
inline constexpr const char* kCrystalParticleVS=R"GLSL(
precision highp float;
precision highp int;
layout(location=0) in vec2 a_corner;
layout(std140) uniform U0 {
    mat4 u_viewProj;
    mat4 u_invVP;
    vec4 u_colorSize;
    vec4 u_meta;
    vec4 u_axisX;
    vec4 u_axisY;
    vec4 u_axisZ;
    vec4 u_animation;
};

uniform highp sampler2D tex0;
uniform highp sampler2D tex1;
uniform highp sampler2D tex2;
out highp vec2 v_ndc;
out highp vec2 v_uv;
flat out highp vec4 v_particle;
flat out highp float v_depth;
flat out highp vec4 v_axisX,v_axisY,v_axisZ;

struct CrystalProxy {vec4 position;vec2 ndc;vec2 uv;float depth;};
bool crystalFinite4(vec4 v){return !any(isnan(v))&&!any(isinf(v));}
bool crystalFinite1(float v){return !isnan(v)&&!isinf(v);}
CrystalProxy crystalProxy(vec2 corner,vec4 particle,mat4 vp,vec4 colorSize,vec4 meta,vec4 axisX,vec4 axisY,vec4 axisZ){
    CrystalProxy o;
    o.position=vec4(2.0,2.0,0.5,1.0);o.ndc=vec2(0.0);o.uv=vec2(0.0);o.depth=-1.0;
    if(!(particle.w>0.0)||!crystalFinite4(particle))return o;
    vec2 lo=vec2(1e20),hi=vec2(-1e20);
    // Project the whole oriented bounding box. A center-plane quad can
    // under-cover a nearby crystal. Reject eye-plane crossings rather
    // than issuing an unbounded full-screen proxy for each particle.
    for(int i=0;i<8;++i){
        vec3 s=vec3((i&1)!=0?1.0:-1.0,(i&2)!=0?1.0:-1.0,(i&4)!=0?1.0:-1.0);
        vec3 offset=axisX.xyz*s.x+axisY.xyz*s.y+axisZ.xyz*(s.z*axisZ.w*0.5);
        vec4 c=vp*vec4(particle.xyz+offset*colorSize.w,1.0);
        if(!crystalFinite4(c)||!(c.w>1e-6))return o;
        vec2 p=c.xy/c.w;
        lo=min(lo,p);hi=max(hi,p);
    }
    vec2 halfExtent=(hi-lo)*0.5;
    if(!(halfExtent.x>1e-8&&halfExtent.y>1e-8))return o;
    vec2 a=max(lo,vec2(-1.0)),b=min(hi,vec2(1.0));
    if(!(a.x<b.x&&a.y<b.y))return o;
    vec4 center=vp*vec4(particle.xyz,1.0);
    if(!crystalFinite4(center)||!(center.w>1e-6))return o;
    float depth=center.z/center.w;
    o.depth=meta.w>0.5?depth:depth*0.5+0.5;
    o.ndc=mix(a,b,corner*0.5+0.5);
    o.uv=(o.ndc-(hi+lo)*0.5)/halfExtent;
    // Actual resolved depth is emitted by the fragment, never proxy z.
    o.position=vec4(o.ndc,0.5,1.0);
    return o;
}


uint crystalBirthId(vec4 raw){
    uvec4 b=uvec4(floor(raw*255.0+0.5));
    return b.x|(b.y<<8u)|(b.z<<16u)|(b.w<<24u);
}
uint crystalBirthMix(uint v){
    v^=v>>16u;v*=0x7feb352du;v^=v>>15u;v*=0x846ca68bu;return v^(v>>16u);
}
float crystalBirthRandom(uint id,uint salt,uint channel){
    return float(crystalBirthMix(id^crystalBirthMix(salt)^crystalBirthMix(channel))>>8u)*(1.0/16777215.0);
}
vec3 crystalRotate(vec3 v,vec3 axis,float angle){
    float c=cos(angle),s=sin(angle);
    return v*c+cross(axis,v)*s+axis*dot(axis,v)*(1.0-c);
}
// All orientation and shape data are computed once per vertex from the
// original birth ID, NOT instance index, sorted rank, camera or world position.
// Identical values are flat-interpolated for the proxy and fragment ray.
void crystalParticleAxes(uint id,float remaining,vec4 animation,
                         inout vec4 x,inout vec4 y,inout vec4 z){
    float variation=animation.x,turns=animation.y;
    if(!(variation>0.0||turns>0.0))return;
    uint salt=uint(animation.w);
    float r0=crystalBirthRandom(id,salt,0u);
    float r1=crystalBirthRandom(id,salt,1u);
    float r2=crystalBirthRandom(id,salt,2u);
    float r3=crystalBirthRandom(id,salt,3u);
    float r4=crystalBirthRandom(id,salt,4u);
    float r5=crystalBirthRandom(id,salt,5u);
    float r6=crystalBirthRandom(id,salt,6u);
    float r7=crystalBirthRandom(id,salt,7u);
    const float tau=6.283185307179586;
    x.w=mix(x.w,0.82+0.10*r0,variation);
    y.w=mix(y.w,0.24+0.12*r1,variation);
    // Uniform sphere direction in the authored orthonormal world basis.
    float h=2.0*r2-1.0;
    float radial=sqrt(max(0.0,1.0-h*h));
    float azimuth=tau*r3;
    vec3 axis=normalize(x.xyz*(radial*cos(azimuth))+y.xyz*(radial*sin(azimuth))+z.xyz*h);
    float yaw=variation*tau*r4;
    x.xyz=crystalRotate(x.xyz,z.xyz,yaw);
    y.xyz=crystalRotate(y.xyz,z.xyz,yaw);
    float lifePhase=clamp(1.0-remaining,0.0,1.0);
    float angle=variation*1.3*(r5-0.5)+tau*turns*lifePhase*mix(0.65,1.35,r6)*(r7<0.5?-1.0:1.0);
    x.xyz=crystalRotate(x.xyz,axis,angle);
    y.xyz=crystalRotate(y.xyz,axis,angle);
    z.xyz=crystalRotate(z.xyz,axis,angle);
}

void main(){
    int instance=gl_InstanceID,width=int(u_meta.x);
    int slot=u_meta.y>0.5?int(texelFetch(tex1,ivec2(instance%width,instance/width),0).x+0.5):instance;
    ivec2 address=ivec2(slot%width,slot/width);
    vec4 p=texelFetch(tex0,address,0);
    vec4 x=u_axisX,y=u_axisY,z=u_axisZ;
    if((u_animation.x>0.0||u_animation.y>0.0)&&p.w>0.0){
        uint id=crystalBirthId(texelFetch(tex2,address,0));
        if(id==0u)p.w=0.0;
        else crystalParticleAxes(id,p.w,u_animation,x,y,z);
    }
    CrystalProxy o=crystalProxy(a_corner,p,u_viewProj,u_colorSize,u_meta,x,y,z);
    gl_Position=o.position;v_ndc=o.ndc;v_uv=o.uv;v_particle=p;v_depth=o.depth;
    v_axisX=x;v_axisY=y;v_axisZ=z;
}
)GLSL";
inline const std::string kCrystalParticleFS=std::string(R"GLSL(
precision highp float;
precision highp int;
layout(std140) uniform U0 {
    mat4 u_viewProj;
    mat4 u_invVP;
    vec4 u_colorSize;
    vec4 u_meta;
    vec4 u_axisX;
    vec4 u_axisY;
    vec4 u_axisZ;
    vec4 u_animation;
};

in highp vec2 v_ndc;
in highp vec2 v_uv;
flat in highp vec4 v_particle;
flat in highp float v_depth;
flat in highp vec4 v_axisX,v_axisY,v_axisZ;
out highp vec4 o_color;
bool crystalFinite4(vec4 v){return !any(isnan(v))&&!any(isinf(v));}
bool crystalFinite1(float v){return !isnan(v)&&!isinf(v);}

)GLSL")+render::macro::kCrystalGlsl+R"GLSL(

struct CrystalSample {float alpha;float depth;};
float crystalRayDepth(vec2 ndc,vec4 particle,mat4 vp,mat4 invVP,vec4 colorSize,vec4 meta,vec4 axisX,vec4 axisY,vec4 axisZ){
    float zn=meta.w>0.5?0.0:-1.0;
    vec4 h0=invVP*vec4(ndc,zn,1.0);
    vec4 h1=invVP*vec4(ndc,(zn+1.0)*0.5,1.0);
    if(!crystalFinite4(h0)||!crystalFinite4(h1)||abs(h0.w)<1e-10||abs(h1.w)<1e-10)return -1.0;
    vec3 nearPoint=h0.xyz/h0.w;
    vec3 direction=h1.xyz/h1.w-nearPoint;
    float len=length(direction);
    if(!(len>1e-8)||!crystalFinite1(len))return -1.0;
    direction/=len;
    float radius=colorSize.w;
    // Start just before the circumscribed solid, or at the near plane.
    // t is measured in units of authored radius; no large ray interval.
    vec3 relative=nearPoint-particle.xyz;
    float start=max(0.0,-dot(relative,direction)-2.0*radius);
    vec3 qWorld=(relative+direction*start)/radius;
    vec3 q=vec3(dot(qWorld,axisX.xyz),dot(qWorld,axisY.xyz),dot(qWorld,axisZ.xyz)/axisZ.w+0.5);
    vec3 d=vec3(dot(direction,axisX.xyz),dot(direction,axisY.xyz),dot(direction,axisZ.xyz)/axisZ.w);
    MacroCrystalInterval hit;
    if(!macroCrystalShapeHit(uint(meta.z),q,d,0.0,4.0,axisX.w,axisY.w,false,hit))return -1.0;
    vec4 c=vp*vec4(nearPoint+direction*(start+hit.lo*radius),1.0);
    if(!crystalFinite4(c)||!(c.w>1e-6))return -1.0;
    float depth=c.z/c.w;
    if(meta.w<0.5)depth=depth*0.5+0.5;
    if(!(depth>=0.0&&depth<=1.0))return -1.0;
    return depth;
}
CrystalSample crystalSample(vec2 ndc,vec2 uv,vec4 particle,float coarseDepth,mat4 vp,mat4 invVP,vec4 colorSize,vec4 meta,vec4 axisX,vec4 axisY,vec4 axisZ,bool edgeAA){
    CrystalSample o;o.alpha=0.0;o.depth=0.0;
    // Derivatives before any divergent per-fragment ray/miss decisions.
    vec2 pixelX=dFdx(ndc),pixelY=dFdy(ndc);
    float footprint=max(length(dFdx(uv)),length(dFdy(uv)));
    float radiusPixels=1.0/max(footprint,1e-8);
    float detail=smoothstep(5.0,24.0,radiusPixels);
    if(!(particle.w>0.0))return o;
    bool centerValid=coarseDepth>=0.0&&coarseDepth<=1.0;
    float coarse=centerValid?clamp(1.0-dot(uv,uv),0.0,1.0)*(meta.z<8.5?0.85:0.40):0.0;
    o.alpha=coarse*(1.0-detail);o.depth=clamp(coarseDepth,0.0,1.0);
    // At unresolved footprints the 1/19-piece intersection is skipped.
    if(!(detail>0.0))return o;
    // Opt-in deterministic 2x2 subpixel coverage. No extra ray when
    // disabled, and zero intersections for the fully unresolved tier.
    // Nearest covered hit supplies pixel depth; subpixel occlusion itself
    // remains approximate (one native depth value per transparent fragment).
    float depth=2.0,coverage=0.0;
    int taps=edgeAA?4:1;
    for(int i=0;i<taps;++i){
        vec2 sampleNdc=ndc;
        if(edgeAA)sampleNdc+=pixelX*((i&1)!=0?0.25:-0.25)+
                             pixelY*((i&2)!=0?0.25:-0.25);
        float d=crystalRayDepth(sampleNdc,particle,vp,invVP,colorSize,meta,axisX,axisY,axisZ);
        if(d>=0.0){depth=min(depth,d);coverage+=1.0;}
    }
    if(!(coverage>0.0))return o;
    o.alpha=mix(coarse,coverage/float(taps),detail);
    o.depth=centerValid?mix(coarseDepth,depth,detail):depth;
    return o;
}

void main(){
    CrystalSample s=crystalSample(v_ndc,v_uv,v_particle,v_depth,u_viewProj,u_invVP,u_colorSize,u_meta,v_axisX,v_axisY,v_axisZ,u_animation.z>0.5);
    if(!(s.alpha>0.0))discard;
    gl_FragDepth=s.depth;
    o_color=vec4(u_colorSize.rgb,v_particle.w*s.alpha);
}
)GLSL";
// WebGL has no Metal backend; keep the source interface without its payload.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline const std::string kCrystalParticleMetal;
#else
inline const std::string kCrystalParticleMetal=std::string(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct U0 {
    float4x4 viewProj,invVP;
    float4 colorSize,meta,axisX,axisY,axisZ,animation;
};
struct VIn {float2 corner [[attribute(0)]];};
struct VOut {
    float4 position [[position]];
    float2 ndc,uv;
    float4 particle [[flat]];
    float depth [[flat]];
    float4 axisX [[flat]];
    float4 axisY [[flat]];
    float4 axisZ [[flat]];
};

struct CrystalProxy {float4 position;float2 ndc;float2 uv;float depth;};
bool crystalFinite4(float4 v){return all(isfinite(v));}
bool crystalFinite1(float v){return isfinite(v);}
CrystalProxy crystalProxy(float2 corner,float4 particle,float4x4 vp,float4 colorSize,float4 meta,float4 axisX,float4 axisY,float4 axisZ){
    CrystalProxy o;
    o.position=float4(2.0f,2.0f,0.5f,1.0f);o.ndc=float2(0.0f);o.uv=float2(0.0f);o.depth=-1.0f;
    if(!(particle.w>0.0f)||!crystalFinite4(particle))return o;
    float2 lo=float2(1e20f),hi=float2(-1e20f);
    // Project the whole oriented bounding box. A center-plane quad can
    // under-cover a nearby crystal. Reject eye-plane crossings rather
    // than issuing an unbounded full-screen proxy for each particle.
    for(int i=0;i<8;++i){
        float3 s=float3((i&1)!=0?1.0f:-1.0f,(i&2)!=0?1.0f:-1.0f,(i&4)!=0?1.0f:-1.0f);
        float3 offset=axisX.xyz*s.x+axisY.xyz*s.y+axisZ.xyz*(s.z*axisZ.w*0.5f);
        float4 c=vp*float4(particle.xyz+offset*colorSize.w,1.0f);
        if(!crystalFinite4(c)||!(c.w>1e-6f))return o;
        float2 p=c.xy/c.w;
        lo=min(lo,p);hi=max(hi,p);
    }
    float2 halfExtent=(hi-lo)*0.5f;
    if(!(halfExtent.x>1e-8f&&halfExtent.y>1e-8f))return o;
    float2 a=max(lo,float2(-1.0f)),b=min(hi,float2(1.0f));
    if(!(a.x<b.x&&a.y<b.y))return o;
    float4 center=vp*float4(particle.xyz,1.0f);
    if(!crystalFinite4(center)||!(center.w>1e-6f))return o;
    float depth=center.z/center.w;
    o.depth=meta.w>0.5f?depth:depth*0.5f+0.5f;
    o.ndc=mix(a,b,corner*0.5f+0.5f);
    o.uv=(o.ndc-(hi+lo)*0.5f)/halfExtent;
    // Actual resolved depth is emitted by the fragment, never proxy z.
    o.position=float4(o.ndc,0.5f,1.0f);
    return o;
}


uint crystalBirthId(float4 raw){
    uint4 b=uint4(floor(raw*255.0f+0.5f));
    return b.x|(b.y<<8u)|(b.z<<16u)|(b.w<<24u);
}
uint crystalBirthMix(uint v){
    v^=v>>16u;v*=0x7feb352du;v^=v>>15u;v*=0x846ca68bu;return v^(v>>16u);
}
float crystalBirthRandom(uint id,uint salt,uint channel){
    return float(crystalBirthMix(id^crystalBirthMix(salt)^crystalBirthMix(channel))>>8u)*(1.0f/16777215.0f);
}
float3 crystalRotate(float3 v,float3 axis,float angle){
    float c=cos(angle),s=sin(angle);
    return v*c+cross(axis,v)*s+axis*dot(axis,v)*(1.0f-c);
}
// All orientation and shape data are computed once per vertex from the
// original birth ID, NOT instance index, sorted rank, camera or world position.
// Identical values are flat-interpolated for the proxy and fragment ray.
void crystalParticleAxes(uint id,float remaining,float4 animation,
                         thread float4& x,thread float4& y,thread float4& z){
    float variation=animation.x,turns=animation.y;
    if(!(variation>0.0f||turns>0.0f))return;
    uint salt=uint(animation.w);
    float r0=crystalBirthRandom(id,salt,0u);
    float r1=crystalBirthRandom(id,salt,1u);
    float r2=crystalBirthRandom(id,salt,2u);
    float r3=crystalBirthRandom(id,salt,3u);
    float r4=crystalBirthRandom(id,salt,4u);
    float r5=crystalBirthRandom(id,salt,5u);
    float r6=crystalBirthRandom(id,salt,6u);
    float r7=crystalBirthRandom(id,salt,7u);
    const float tau=6.283185307179586f;
    x.w=mix(x.w,0.82f+0.10f*r0,variation);
    y.w=mix(y.w,0.24f+0.12f*r1,variation);
    // Uniform sphere direction in the authored orthonormal world basis.
    float h=2.0f*r2-1.0f;
    float radial=sqrt(max(0.0f,1.0f-h*h));
    float azimuth=tau*r3;
    float3 axis=normalize(x.xyz*(radial*cos(azimuth))+y.xyz*(radial*sin(azimuth))+z.xyz*h);
    float yaw=variation*tau*r4;
    x.xyz=crystalRotate(x.xyz,z.xyz,yaw);
    y.xyz=crystalRotate(y.xyz,z.xyz,yaw);
    float lifePhase=clamp(1.0f-remaining,0.0f,1.0f);
    float angle=variation*1.3f*(r5-0.5f)+tau*turns*lifePhase*mix(0.65f,1.35f,r6)*(r7<0.5f?-1.0f:1.0f);
    x.xyz=crystalRotate(x.xyz,axis,angle);
    y.xyz=crystalRotate(y.xyz,axis,angle);
    z.xyz=crystalRotate(z.xyz,axis,angle);
}

vertex VOut vs_main(VIn in [[stage_in]],uint instance [[instance_id]],
                    constant U0& u [[buffer(1)]],
                    texture2d<float> tex0 [[texture(0)]],texture2d<float> tex1 [[texture(1)]],
                    texture2d<float> tex2 [[texture(2)]]){
    uint width=uint(u.meta.x);
    uint slot=u.meta.y>0.5f?uint(tex1.read(uint2(instance%width,instance/width)).x+0.5f):instance;
    uint2 address=uint2(slot%width,slot/width);
    float4 p=tex0.read(address);
    float4 x=u.axisX,y=u.axisY,z=u.axisZ;
    if((u.animation.x>0.0f||u.animation.y>0.0f)&&p.w>0.0f){
        uint id=crystalBirthId(tex2.read(address));
        if(id==0u)p.w=0.0f;
        else crystalParticleAxes(id,p.w,u.animation,x,y,z);
    }
    CrystalProxy v=crystalProxy(in.corner,p,u.viewProj,u.colorSize,u.meta,x,y,z);
    VOut o;o.position=v.position;o.ndc=v.ndc;o.uv=v.uv;o.particle=p;o.depth=v.depth;
    o.axisX=x;o.axisY=y;o.axisZ=z;return o;
}
)MSL")+render::macro::kCrystalMsl+R"MSL(

struct CrystalSample {float alpha;float depth;};
float crystalRayDepth(float2 ndc,float4 particle,float4x4 vp,float4x4 invVP,float4 colorSize,float4 meta,float4 axisX,float4 axisY,float4 axisZ){
    float zn=meta.w>0.5f?0.0f:-1.0f;
    float4 h0=invVP*float4(ndc,zn,1.0f);
    float4 h1=invVP*float4(ndc,(zn+1.0f)*0.5f,1.0f);
    if(!crystalFinite4(h0)||!crystalFinite4(h1)||abs(h0.w)<1e-10f||abs(h1.w)<1e-10f)return -1.0f;
    float3 nearPoint=h0.xyz/h0.w;
    float3 direction=h1.xyz/h1.w-nearPoint;
    float len=length(direction);
    if(!(len>1e-8f)||!crystalFinite1(len))return -1.0f;
    direction/=len;
    float radius=colorSize.w;
    // Start just before the circumscribed solid, or at the near plane.
    // t is measured in units of authored radius; no large ray interval.
    float3 relative=nearPoint-particle.xyz;
    float start=max(0.0f,-dot(relative,direction)-2.0f*radius);
    float3 qWorld=(relative+direction*start)/radius;
    float3 q=float3(dot(qWorld,axisX.xyz),dot(qWorld,axisY.xyz),dot(qWorld,axisZ.xyz)/axisZ.w+0.5f);
    float3 d=float3(dot(direction,axisX.xyz),dot(direction,axisY.xyz),dot(direction,axisZ.xyz)/axisZ.w);
    MacroCrystalInterval hit;
    if(!macroCrystalShapeHit(uint(meta.z),q,d,0.0f,4.0f,axisX.w,axisY.w,false,hit))return -1.0f;
    float4 c=vp*float4(nearPoint+direction*(start+hit.lo*radius),1.0f);
    if(!crystalFinite4(c)||!(c.w>1e-6f))return -1.0f;
    float depth=c.z/c.w;
    if(meta.w<0.5f)depth=depth*0.5f+0.5f;
    if(!(depth>=0.0f&&depth<=1.0f))return -1.0f;
    return depth;
}
CrystalSample crystalSample(float2 ndc,float2 uv,float4 particle,float coarseDepth,float4x4 vp,float4x4 invVP,float4 colorSize,float4 meta,float4 axisX,float4 axisY,float4 axisZ,bool edgeAA){
    CrystalSample o;o.alpha=0.0f;o.depth=0.0f;
    // Derivatives before any divergent per-fragment ray/miss decisions.
    float2 pixelX=dfdx(ndc),pixelY=dfdy(ndc);
    float footprint=max(length(dfdx(uv)),length(dfdy(uv)));
    float radiusPixels=1.0f/max(footprint,1e-8f);
    float detail=smoothstep(5.0f,24.0f,radiusPixels);
    if(!(particle.w>0.0f))return o;
    bool centerValid=coarseDepth>=0.0f&&coarseDepth<=1.0f;
    float coarse=centerValid?clamp(1.0f-dot(uv,uv),0.0f,1.0f)*(meta.z<8.5f?0.85f:0.40f):0.0f;
    o.alpha=coarse*(1.0f-detail);o.depth=clamp(coarseDepth,0.0f,1.0f);
    // At unresolved footprints the 1/19-piece intersection is skipped.
    if(!(detail>0.0f))return o;
    // Opt-in deterministic 2x2 subpixel coverage. No extra ray when
    // disabled, and zero intersections for the fully unresolved tier.
    // Nearest covered hit supplies pixel depth; subpixel occlusion itself
    // remains approximate (one native depth value per transparent fragment).
    float depth=2.0f,coverage=0.0f;
    int taps=edgeAA?4:1;
    for(int i=0;i<taps;++i){
        float2 sampleNdc=ndc;
        if(edgeAA)sampleNdc+=pixelX*((i&1)!=0?0.25f:-0.25f)+
                             pixelY*((i&2)!=0?0.25f:-0.25f);
        float d=crystalRayDepth(sampleNdc,particle,vp,invVP,colorSize,meta,axisX,axisY,axisZ);
        if(d>=0.0f){depth=min(depth,d);coverage+=1.0f;}
    }
    if(!(coverage>0.0f))return o;
    o.alpha=mix(coarse,coverage/float(taps),detail);
    o.depth=centerValid?mix(coarseDepth,depth,detail):depth;
    return o;
}

struct CrystalOut {float4 color [[color(0)]];float depth [[depth(any)]];};
fragment CrystalOut fs_main(VOut in [[stage_in]],constant U0& u [[buffer(1)]]){
    CrystalSample s=crystalSample(in.ndc,in.uv,in.particle,in.depth,u.viewProj,u.invVP,u.colorSize,u.meta,in.axisX,in.axisY,in.axisZ,u.animation.z>0.5f);
    if(!(s.alpha>0.0f))discard_fragment();
    CrystalOut o;o.color=float4(u.colorSize.rgb,in.particle.w*s.alpha);o.depth=s.depth;return o;
}
)MSL";
#endif
} // namespace aiverse::fx::gpu_render_shaders
