#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"
// Shared shader implementation of the normalized 1/19-piece crystal solid.
// Surface MACRO supplies its cell variation; SpectraFX supplies emitter variation.
// No material, camera, particle slot or texture dependency.
namespace aiverse::render::macro {
AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kCrystalGlsl,
    R"GLSL(
// Normalized crystal prisms, identical topology to MacroCrystal.h.
// Clip a broad slab first; only candidates intersecting the bounding
// square and thickness evaluate the 1 or 19 convex pieces.
struct MacroCrystalInterval {float lo;float hi;vec3 exitNormal;};
vec2 macroCrystalAxis(uint i){
    i=i%6u;
    if(i==0u)return vec2(1.0,0.0);
    if(i==1u)return vec2(0.5,0.8660254037844386);
    if(i==2u)return vec2(-0.5,0.8660254037844386);
    if(i==3u)return vec2(-1.0,0.0);
    if(i==4u)return vec2(-0.5,-0.8660254037844386);
    return vec2(0.5,-0.8660254037844386);
}
bool macroClipCrystalPlane(vec3 q,vec3 d,vec3 n,float offset,inout MacroCrystalInterval hit){
    float speed=dot(n,d),distance=offset-dot(n,q);
    if(!(!isnan(speed)&&!isinf(speed))||!(!isnan(distance)&&!isinf(distance)))return false;
    if(speed==0.0)return distance>=0.0;
    float t=distance/speed;
    if(!(!isnan(t)&&!isinf(t)))return false;
    if(speed>0.0&&t<hit.hi){hit.hi=t;hit.exitNormal=n;}
    else if(speed<0.0)hit.lo=max(hit.lo,t);
    return hit.hi>hit.lo;
}
bool macroClipCrystalHex(vec3 q,vec3 d,float apothem,inout MacroCrystalInterval hit){
    for(uint i=0u;i<6u;++i)
        if(!macroClipCrystalPlane(q,d,vec3(macroCrystalAxis(i),0.0),apothem,hit))return false;
    return true;
}
bool macroClipCrystalArm(vec3 q,vec3 d,vec2 origin,vec2 axis,float start,float end,float width,inout MacroCrystalInterval hit){
    vec3 a=vec3(axis,0.0),b=vec3(-axis.y,axis.x,0.0);
    q-=vec3(origin,0.0);
    if(!macroClipCrystalPlane(q,d,a,end,hit))return false;
    if(!macroClipCrystalPlane(q,d,-a,-start,hit))return false;
    if(!macroClipCrystalPlane(q,d,b,width,hit))return false;
    return macroClipCrystalPlane(q,d,-b,width,hit);
}
void macroAcceptCrystal(MacroCrystalInterval candidate,bool last,inout bool found,inout MacroCrystalInterval best){
    if(!found||(last?candidate.hi>best.hi:candidate.lo<best.lo)){best=candidate;found=true;}
}
bool macroCrystalShapeHit(uint grainLayout,vec3 q,vec3 d,float minRay,float maxRay,float armLength,float branchLength,bool last,out MacroCrystalInterval best){
    if((grainLayout!=8u&&grainLayout!=9u)||any(isnan(q))||any(isinf(q))||any(isnan(d))||any(isinf(d))||!(dot(d,d)>0.0)||
       !(!isnan(minRay)&&!isinf(minRay))||!(!isnan(maxRay)&&!isinf(maxRay))||!(maxRay>minRay))return false;
    MacroCrystalInterval slab;slab.lo=minRay;slab.hi=maxRay;slab.exitNormal=vec3(0.0);
    best=slab;
    if(!macroClipCrystalPlane(q,d,vec3(0.0,0.0,1.0),1.0,slab)||
       !macroClipCrystalPlane(q,d,vec3(0.0,0.0,-1.0),0.0,slab)||
       !macroClipCrystalPlane(q,d,vec3(1.0,0.0,0.0),1.0,slab)||
       !macroClipCrystalPlane(q,d,vec3(-1.0,0.0,0.0),1.0,slab)||
       !macroClipCrystalPlane(q,d,vec3(0.0,1.0,0.0),1.0,slab)||
       !macroClipCrystalPlane(q,d,vec3(0.0,-1.0,0.0),1.0,slab))return false;
    bool found=false;MacroCrystalInterval candidate=slab;
    if(macroClipCrystalHex(q,d,grainLayout==8u?0.8:0.20,candidate))
        macroAcceptCrystal(candidate,last,found,best);
    if(grainLayout==9u){
        for(uint i=0u;i<6u;++i){
            vec2 a=macroCrystalAxis(i);
            candidate=slab;
            if(macroClipCrystalArm(q,d,vec2(0.0),a,0.10,armLength,0.10,candidate))
                macroAcceptCrystal(candidate,last,found,best);
            vec2 origin=a*0.40;
            for(uint b=0u;b<2u;++b){
                candidate=slab;
                if(macroClipCrystalArm(q,d,origin,macroCrystalAxis(i+(b==0u?1u:5u)),0.0,branchLength,0.075,candidate))
                    macroAcceptCrystal(candidate,last,found,best);
            }
        }
    }
    return found;
}
)GLSL");
// WebGL has no Metal backend; keep the source interface without its payload.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kCrystalMsl="";
#else
inline constexpr const char* kCrystalMsl=R"MSL(
// Normalized crystal prisms, identical topology to MacroCrystal.h.
// Clip a broad slab first; only candidates intersecting the bounding
// square and thickness evaluate the 1 or 19 convex pieces.
struct MacroCrystalInterval {float lo;float hi;float3 exitNormal;};
float2 macroCrystalAxis(uint i){
    i=i%6u;
    if(i==0u)return float2(1.0f,0.0f);
    if(i==1u)return float2(0.5f,0.8660254037844386f);
    if(i==2u)return float2(-0.5f,0.8660254037844386f);
    if(i==3u)return float2(-1.0f,0.0f);
    if(i==4u)return float2(-0.5f,-0.8660254037844386f);
    return float2(0.5f,-0.8660254037844386f);
}
bool macroClipCrystalPlane(float3 q,float3 d,float3 n,float offset,thread MacroCrystalInterval& hit){
    float speed=dot(n,d),distance=offset-dot(n,q);
    if(!isfinite(speed)||!isfinite(distance))return false;
    if(speed==0.0f)return distance>=0.0f;
    float t=distance/speed;
    if(!isfinite(t))return false;
    if(speed>0.0f&&t<hit.hi){hit.hi=t;hit.exitNormal=n;}
    else if(speed<0.0f)hit.lo=max(hit.lo,t);
    return hit.hi>hit.lo;
}
bool macroClipCrystalHex(float3 q,float3 d,float apothem,thread MacroCrystalInterval& hit){
    for(uint i=0u;i<6u;++i)
        if(!macroClipCrystalPlane(q,d,float3(macroCrystalAxis(i),0.0f),apothem,hit))return false;
    return true;
}
bool macroClipCrystalArm(float3 q,float3 d,float2 origin,float2 axis,float start,float end,float width,thread MacroCrystalInterval& hit){
    float3 a=float3(axis,0.0f),b=float3(-axis.y,axis.x,0.0f);
    q-=float3(origin,0.0f);
    if(!macroClipCrystalPlane(q,d,a,end,hit))return false;
    if(!macroClipCrystalPlane(q,d,-a,-start,hit))return false;
    if(!macroClipCrystalPlane(q,d,b,width,hit))return false;
    return macroClipCrystalPlane(q,d,-b,width,hit);
}
void macroAcceptCrystal(MacroCrystalInterval candidate,bool last,thread bool& found,thread MacroCrystalInterval& best){
    if(!found||(last?candidate.hi>best.hi:candidate.lo<best.lo)){best=candidate;found=true;}
}
bool macroCrystalShapeHit(uint layout,float3 q,float3 d,float minRay,float maxRay,float armLength,float branchLength,bool last,thread MacroCrystalInterval& best){
    if((layout!=8u&&layout!=9u)||!all(isfinite(q))||!all(isfinite(d))||!(dot(d,d)>0.0f)||
       !isfinite(minRay)||!isfinite(maxRay)||!(maxRay>minRay))return false;
    MacroCrystalInterval slab;slab.lo=minRay;slab.hi=maxRay;slab.exitNormal=float3(0.0f);
    best=slab;
    if(!macroClipCrystalPlane(q,d,float3(0.0f,0.0f,1.0f),1.0f,slab)||
       !macroClipCrystalPlane(q,d,float3(0.0f,0.0f,-1.0f),0.0f,slab)||
       !macroClipCrystalPlane(q,d,float3(1.0f,0.0f,0.0f),1.0f,slab)||
       !macroClipCrystalPlane(q,d,float3(-1.0f,0.0f,0.0f),1.0f,slab)||
       !macroClipCrystalPlane(q,d,float3(0.0f,1.0f,0.0f),1.0f,slab)||
       !macroClipCrystalPlane(q,d,float3(0.0f,-1.0f,0.0f),1.0f,slab))return false;
    bool found=false;MacroCrystalInterval candidate=slab;
    if(macroClipCrystalHex(q,d,layout==8u?0.8f:0.20f,candidate))
        macroAcceptCrystal(candidate,last,found,best);
    if(layout==9u){
        for(uint i=0u;i<6u;++i){
            float2 a=macroCrystalAxis(i);
            candidate=slab;
            if(macroClipCrystalArm(q,d,float2(0.0f),a,0.10f,armLength,0.10f,candidate))
                macroAcceptCrystal(candidate,last,found,best);
            float2 origin=a*0.40f;
            for(uint b=0u;b<2u;++b){
                candidate=slab;
                if(macroClipCrystalArm(q,d,origin,macroCrystalAxis(i+(b==0u?1u:5u)),0.0f,branchLength,0.075f,candidate))
                    macroAcceptCrystal(candidate,last,found,best);
            }
        }
    }
    return found;
}
)MSL";
#endif
} // namespace aiverse::render::macro
