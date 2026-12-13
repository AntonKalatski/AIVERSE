// Combined terrain relief is not a single bilinear chart. Use the actual
// canonical terrain taps and conservative slope certificates for bounded
// nearest positive intersection before publishing native depth.
// No independent depth averaging, new mesh, or persistent points.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapVirtualShaders.h"
#include "engine/render/MacroBoundedReliefSearchShaders.h"

namespace aiverse::render::shaders {
inline constexpr const char* kTerrainMacroCombinedReliefGLSL=R"GLSL(
struct TerrainMacroCombinedSlot {
    vec4 rows;
    vec2 phase,gx,gy;
    ivec2 anchor,size;
    int layer,pbrLayer;
    float rawBound,amplitude,bound,slope,blendSlope,frequency;
};
struct TerrainMacroCombinedRay {
    TerrainMacroCombinedSlot a,b;
    vec3 toward;
    vec4 search;
    float rise,limit,bound,weight,strength;
    uint slotA,slotB;
    bool mixed,noDetile,monotone;
};
bool terrainMacroCombinedFinite(float x) {return !isnan(x)&&!isinf(x);}
vec2 terrainMacroCombinedUV(TerrainMacroCombinedSlot q,vec2 p) {
    return q.phase+vec2(dot(q.rows.xy,p),dot(q.rows.zw,p));
}
bool terrainMacroPrepareCombinedSlot(uint slot,TerrainControlDecoded c,
        vec2 p,vec2 dx,vec2 dy,float footprint,float chartError,
        TerrainMacroGrainSlot mp,out TerrainMacroCombinedSlot q) {
    if(mp.keys.w==0u||mp.keys.z<2u||!(mp.grain.w>0.0)||
       !(mp.grain.y>0.0&&mp.grain.z>0.0))return false;
    q.size=ivec2(mp.shape.xy);
    if(any(lessThan(q.size,ivec2(2)))||any(greaterThanEqual(q.size,ivec2(513))))return false;
    int x=int(c.rotation*8u+c.scaleCode)*3;
    q.rows=texelFetch(tex6,ivec2(x,int(slot)),0);
    q.phase=texelFetch(tex6,ivec2(x+1,int(slot)),0).xy;
    vec4 parts=texelFetch(tex6,ivec2(x+2,int(slot)),0);
    q.anchor=ivec2(parts.xy)*65536+ivec2(parts.zw);
    if(!macroFinite2(q.rows.xy)||!macroFinite2(q.rows.zw)||!macroFinite2(q.phase))return false;
    q.frequency=max(length(q.rows.xy),length(q.rows.zw));
    if(!(q.frequency>0.0)||!terrainMacroCombinedFinite(q.frequency))return false;
    q.gx=vec2(dot(q.rows.xy,dx),dot(q.rows.zw,dx));
    q.gy=vec2(dot(q.rows.xy,dy),dot(q.rows.zw,dy));
    vec2 uv=terrainMacroCombinedUV(q,p);
    if(!macroFinite2(uv)||!macroFinite2(q.gx)||!macroFinite2(q.gy)||
       max(abs(uv.x),abs(uv.y))>=1024.0||max(length(q.gx),length(q.gy))>1.0)return false;
    float scale=exp2((3.0-float(c.scaleCode))*0.5);
    float pitch=min(mp.metric.x/float(q.size.x),mp.metric.y/float(q.size.y))*scale;
    // UV multiplication chartError and local world chartError both matter.
    float uvPrecision=max(abs(uv.x),abs(uv.y))*0.0000002384185791015625;
    if(!(pitch>0.0)||chartError>=pitch*0.125||
       uvPrecision*float(max(q.size.x,q.size.y))>=0.125)return false;
    float fade=1.0-smoothstep(0.25,1.0,max(footprint,chartError)/pitch);
    q.rawBound=mp.grain.w;
    q.amplitude=scale*fade;
    q.bound=q.rawBound*min(1.0,q.amplitude);
    // A quarter-turn can exchange U and V; the L1 sum is conservative
    // under arbitrary ray direction. Each detile smoothstep contributes
    // at most .375 * (2 * bound) in each UV component.
    q.slope=((mp.grain.y+mp.grain.z)*q.amplitude+
        (c.noDetile?0.0:1.5*q.bound))*q.frequency*1.0001;
    q.blendSlope=mp.shape.w>0.0?
        (2.0*mp.shape.w+(c.noDetile?0.0:0.75))*q.frequency*1.0001:-1.0;
    q.layer=int(mp.keys.w)-1;
    q.pbrLayer=int(u_palette[int(slot)].z);
    return terrainMacroCombinedFinite(q.bound)&&terrainMacroCombinedFinite(q.slope)&&
           terrainMacroCombinedFinite(q.blendSlope);
}
bool terrainMacroPrepareCombined(TerrainControlDecoded c,ivec2 cell,
        vec3 position,vec3 n,vec3 px,vec3 py,vec3 eye,bool blendHeightDirect,
        TerrainMacroGrainSlot ma,TerrainMacroGrainSlot mb,out TerrainMacroCombinedRay r) {
    if(n.y<=0.99||u_control.w<=0||!macroFinite3(position)||!macroFinite3(n)||
       !macroFinite3(px)||!macroFinite3(py))return false;
    ivec2 rel=cell-u_control.xy;
    if(any(lessThan(rel,ivec2(0)))||any(greaterThanEqual(rel,ivec2(u_control.z))))return false;
    vec2 p=position.xz,dx=px.xz,dy=py.xz;
    float footprint=max(length(px),length(py));
    float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625;
    r.slotA=c.weight>=1.0?c.overlaySlot:c.baseSlot;r.slotB=c.overlaySlot;
    r.mixed=c.weight>0.0&&c.weight<1.0&&c.baseSlot!=c.overlaySlot;
    r.noDetile=c.noDetile;r.weight=r.mixed?c.weight:0.0;
    r.strength=r.mixed?u_materialParams.x:0.0;
    if(!(r.strength>=0.0&&r.strength<=8.0))return false;
    if(!terrainMacroPrepareCombinedSlot(r.slotA,c,p,dx,dy,footprint,chartError,ma,r.a))return false;
    r.b=r.a;
    if(r.mixed&&!terrainMacroPrepareCombinedSlot(r.slotB,c,p,dx,dy,footprint,chartError,mb,r.b))return false;
    // Only the ACTUAL direct normalized height channels have a
    // continuity certificate. VT color/normal may still stream.
    // Paint-only blending does not sample the height channel.
    if(r.strength>0.0&&(!blendHeightDirect||r.a.blendSlope<0.0||r.b.blendSlope<0.0))return false;
    float slope=max(r.a.slope,r.b.slope);
    if(r.strength>0.0)
        slope+=(r.a.bound+r.b.bound)*0.174*r.strength*(r.a.blendSlope+r.b.blendSlope);
    r.bound=max(r.a.bound,r.b.bound);
    if(!(r.bound>0.0)||!terrainMacroCombinedFinite(slope))return false;
    r.toward=ma.view.xyz;
    float maxRay=1e6;
    if(ma.view.w<=0.5) {
        vec3 toEye=eye-position;
        maxRay=length(toEye);
        if(!(maxRay>0.0&&maxRay<1e20))return false;
        r.toward=toEye/maxRay;
    }
    if(!macroFinite3(r.toward)||abs(dot(r.toward,r.toward)-1.0)>0.001)return false;
    float normalRay=dot(r.toward,n);
    if(!(normalRay>=0.6))return false;
    // Height is world-Y relief over the local selected terrain plane.
    // The projected ray's rise is dot(ray,N)/N.y, not simply ray.y.
    r.rise=normalRay/n.y;
    float travelRate=length(r.toward.xz);
    // Keep the 18-step monotone fast path; otherwise require the
    // complete positive-ray amplitude envelope and a bounded search.
    r.monotone=r.rise>1.1*slope*travelRate;
    r.search=vec4(0.0);
    if(r.monotone)r.limit=min(r.bound*1.0001/r.rise,maxRay*0.99999);
    else{
        // Allowance for local chart arithmetic/phase rounding, not a
        // substitute for a certified continuous normalized height source.
        float spatialError=4.0*chartError+2e-6/min(r.a.frequency,r.b.frequency);
        float error=r.bound*2e-6+spatialError*slope+4.0*chartError*r.rise;
        if(!macroPrepareBoundedRelief(r.bound,slope,r.rise,travelRate,maxRay,error,r.search))return false;
        r.limit=r.search.x;
    }
    if(!(r.limit>0.0)||!terrainMacroCombinedFinite(r.limit))return false;
    float travel=travelRate*r.limit;
    vec2 local=(p*100.0+vec2(u_origin.zw))/float(u_control.w);
    if(!macroFinite2(local))return false;
    float margin=(travel+footprint+chartError)/ (float(u_control.w)*0.01);
    vec2 frac=fract(local);
    if(!(margin<0.5)||!all(greaterThan(frac,vec2(margin)))||
       !all(lessThan(frac,vec2(1.0-margin))))return false;
    vec2 ua=terrainMacroCombinedUV(r.a,p),ub=terrainMacroCombinedUV(r.b,p);
    // Keep every possible hit inside the same detailed PBR branch.
    if(max(abs(ua.x),abs(ua.y))+travel*r.a.frequency>=1024.0||
       max(abs(ub.x),abs(ub.y))+travel*r.b.frequency>=1024.0)return false;
    return true;
}
float terrainMacroCombinedBilinear(TerrainMacroCombinedSlot q,vec2 uv) {
    vec2 lattice=fract(uv)*vec2(q.size)-0.5;
    ivec2 cell=ivec2(floor(lattice));
    vec2 f=fract(lattice);
    float h00=macroHeightTexel(tex14,q.layer,cell,q.size,q.rawBound,1.0);
    float h10=macroHeightTexel(tex14,q.layer,cell+ivec2(1,0),q.size,q.rawBound,1.0);
    float h01=macroHeightTexel(tex14,q.layer,cell+ivec2(0,1),q.size,q.rawBound,1.0);
    float h11=macroHeightTexel(tex14,q.layer,cell+ivec2(1,1),q.size,q.rawBound,1.0);
    return mix(mix(h00,h10,f.x),mix(h01,h11,f.x),f.y);
}
vec2 terrainMacroCombinedSlotHeight(TerrainMacroCombinedSlot q,
        uint slot,bool noDetile,bool needBlend,vec2 p) {
    vec2 uv=terrainMacroCombinedUV(q,p);
    float h=0.0,blend=0.0;
    for(int i=0;i<4;++i){
        TerrainVirtualTap t=terrainVirtualTap(q.anchor,uv,q.gx,q.gy,slot,noDetile,i);
        if(t.weight<=0.0)continue;
        float tapHeight=terrainMacroCombinedBilinear(q,t.uv);
        h+=t.weight*clamp(tapHeight*q.amplitude,-q.bound,q.bound);
        if(needBlend)blend+=t.weight*textureGrad(tex5,vec3(t.uv,float(q.pbrLayer)),t.dx,t.dy).r;
    }
    return vec2(clamp(h,-q.bound,q.bound),clamp(blend,0.0,1.0));
}
float terrainMacroCombinedField(TerrainMacroCombinedRay r,vec2 p) {
    bool needBlend=r.strength>0.0;
    vec2 a=terrainMacroCombinedSlotHeight(r.a,r.slotA,r.noDetile,needBlend,p);
    if(!r.mixed)return a.x;
    vec2 b=terrainMacroCombinedSlotHeight(r.b,r.slotB,r.noDetile,needBlend,p);
    float w=terrainControlHeightBlend(r.weight,a.y,b.y,r.strength);
    return clamp(mix(a.x,b.x,w),-r.bound,r.bound);
}
MacroRayHit terrainMacroTraceCombined(TerrainMacroCombinedRay r,
        vec3 position,vec3 normal,float baseDepth,mat4 viewProj,float depthZeroToOne) {
    MacroRayHit hit;
    hit.position=position;hit.normal=normal;hit.uv=position.xz;hit.depth=baseDepth;
    hit.hit=false;hit.grainHit=false;hit.traceComplete=true;hit.rayMetres=0.0;
    hit.grainCell=ivec2(0);hit.localMetric=vec2(0.0);hit.localFootprint=0.0;hit.visibility=0.0;
    float f0=terrainMacroCombinedField(r,position.xz);
    if(!terrainMacroCombinedFinite(f0)){hit.traceComplete=false;return hit;}
    if(r.monotone&&f0<=0.0)return hit;
    float lo=0.0,hi=r.limit;
    float fhi=terrainMacroCombinedField(r,(position+r.toward*hi).xz)-r.rise*hi;
    if(!terrainMacroCombinedFinite(fhi)||fhi>0.0){hit.traceComplete=false;return hit;}
    if(r.monotone){
        for(int i=0;i<18;++i){
            float mid=(lo+hi)*0.5;
            if(mid<=lo||mid>=hi)break;
            float f=terrainMacroCombinedField(r,(position+r.toward*mid).xz)-r.rise*mid;
            if(!terrainMacroCombinedFinite(f)){hit.traceComplete=false;return hit;}
            if(f>0.0)lo=mid;else hi=mid;
        }
        if(hi-lo>r.limit*0.00001){hit.traceComplete=false;return hit;}
    }else{
        MacroBoundedReliefSearch search;
        if(!macroBeginBoundedRelief(r.search,f0,fhi,search)){hit.traceComplete=false;return hit;}
        bool complete=false;
        for(int node=0;node<128;++node){
            float mid,witness;
            int action=macroStepBoundedRelief(search,mid,witness);
            if(action==2){lo=witness;hi=search.possibleUpper;complete=true;break;}
            if(action==3)return hit;
            if(action==4)break;
            if(action==0){
                float f=terrainMacroCombinedField(r,(position+r.toward*mid).xz)-r.rise*mid;
                if(!macroSplitBoundedRelief(search,mid,f))break;
            }
        }
        if(!complete){hit.traceComplete=false;return hit;}
    }
    if(!(lo>0.0))return hit;
    vec3 hp=position+r.toward*lo;
    if(!macroFinite3(hp)||dot(hp-position,hp-position)<=0.0)return hit;
    vec4 clip=viewProj*vec4(hp,1.0);
    if(!macroFinite3(clip.xyz)||!terrainMacroCombinedFinite(clip.w)||!(clip.w>0.0))return hit;
    float depth=clip.z/clip.w;
    if(depthZeroToOne<0.5)depth=depth*0.5+0.5;
    if(!(depth>=0.0&&depth<=baseDepth))return hit;
    hit.position=hp;hit.uv=hp.xz;hit.depth=depth;hit.hit=true;hit.rayMetres=lo;
    hit.visibility=1.0;
    return hit;
}
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainMacroCombinedReliefMSL="";
#else
inline constexpr const char* kTerrainMacroCombinedReliefMSL=R"MSL(
struct TerrainMacroCombinedSlot {
    float4 rows;
    float2 phase,gx,gy;
    int2 anchor,size;
    int layer,pbrLayer;
    float rawBound,amplitude,bound,slope,blendSlope,frequency;
};
struct TerrainMacroCombinedRay {
    TerrainMacroCombinedSlot a,b;
    float3 toward;
    float4 search;
    float rise,limit,bound,weight,strength;
    uint slotA,slotB;
    bool mixed,noDetile,monotone;
};
static bool terrainMacroCombinedFinite(float x) {return isfinite(x);}
static float2 terrainMacroCombinedUV(TerrainMacroCombinedSlot q,float2 p) {
    return q.phase+float2(dot(q.rows.xy,p),dot(q.rows.zw,p));
}
static bool terrainMacroPrepareCombinedSlot(constant U2& u,texture2d<float,access::read> tex6,uint slot,TerrainControlDecoded c,
        float2 p,float2 dx,float2 dy,float footprint,float chartError,
        TerrainMacroGrainSlot mp,thread TerrainMacroCombinedSlot& q) {
    if(mp.keys.w==0u||mp.keys.z<2u||!(mp.grain.w>0.0f)||
       !(mp.grain.y>0.0f&&mp.grain.z>0.0f))return false;
    q.size=int2(mp.shape.xy);
    if(any(q.size<int2(2))||any(q.size>=int2(513)))return false;
    int x=int(c.rotation*8u+c.scaleCode)*3;
    q.rows=tex6.read(uint2(x,slot),0);
    q.phase=tex6.read(uint2(x+1,slot),0).xy;
    float4 parts=tex6.read(uint2(x+2,slot),0);
    q.anchor=int2(parts.xy)*65536+int2(parts.zw);
    if(!macroFinite2(q.rows.xy)||!macroFinite2(q.rows.zw)||!macroFinite2(q.phase))return false;
    q.frequency=max(length(q.rows.xy),length(q.rows.zw));
    if(!(q.frequency>0.0f)||!terrainMacroCombinedFinite(q.frequency))return false;
    q.gx=float2(dot(q.rows.xy,dx),dot(q.rows.zw,dx));
    q.gy=float2(dot(q.rows.xy,dy),dot(q.rows.zw,dy));
    float2 uv=terrainMacroCombinedUV(q,p);
    if(!macroFinite2(uv)||!macroFinite2(q.gx)||!macroFinite2(q.gy)||
       max(abs(uv.x),abs(uv.y))>=1024.0f||max(length(q.gx),length(q.gy))>1.0f)return false;
    float scale=exp2((3.0f-float(c.scaleCode))*0.5f);
    float pitch=min(mp.metric.x/float(q.size.x),mp.metric.y/float(q.size.y))*scale;
    // UV multiplication chartError and local world chartError both matter.
    float uvPrecision=max(abs(uv.x),abs(uv.y))*0.0000002384185791015625f;
    if(!(pitch>0.0f)||chartError>=pitch*0.125f||
       uvPrecision*float(max(q.size.x,q.size.y))>=0.125f)return false;
    float fade=1.0f-smoothstep(0.25f,1.0f,max(footprint,chartError)/pitch);
    q.rawBound=mp.grain.w;
    q.amplitude=scale*fade;
    q.bound=q.rawBound*min(1.0f,q.amplitude);
    // A quarter-turn can exchange U and V; the L1 sum is conservative
    // under arbitrary ray direction. Each detile smoothstep contributes
    // at most .375 * (2 * bound) in each UV component.
    q.slope=((mp.grain.y+mp.grain.z)*q.amplitude+
        (c.noDetile?0.0f:1.5f*q.bound))*q.frequency*1.0001f;
    q.blendSlope=mp.shape.w>0.0f?
        (2.0f*mp.shape.w+(c.noDetile?0.0f:0.75f))*q.frequency*1.0001f:-1.0f;
    q.layer=int(mp.keys.w)-1;
    q.pbrLayer=int(u.palette[slot].z);
    return terrainMacroCombinedFinite(q.bound)&&terrainMacroCombinedFinite(q.slope)&&
           terrainMacroCombinedFinite(q.blendSlope);
}
static bool terrainMacroPrepareCombined(constant U2& u,texture2d<float,access::read> tex6,TerrainControlDecoded c,int2 cell,
        float3 position,float3 n,float3 px,float3 py,float3 eye,bool blendHeightDirect,
        TerrainMacroGrainSlot ma,TerrainMacroGrainSlot mb,thread TerrainMacroCombinedRay& r) {
    if(n.y<=0.99f||u.control.w<=0||!macroFinite3(position)||!macroFinite3(n)||
       !macroFinite3(px)||!macroFinite3(py))return false;
    int2 rel=cell-u.control.xy;
    if(any(rel<int2(0))||any(rel>=int2(u.control.z)))return false;
    float2 p=position.xz,dx=px.xz,dy=py.xz;
    float footprint=max(length(px),length(py));
    float chartError=max(abs(p.x),abs(p.y))*0.0000002384185791015625f;
    r.slotA=c.weight>=1.0f?c.overlaySlot:c.baseSlot;r.slotB=c.overlaySlot;
    r.mixed=c.weight>0.0f&&c.weight<1.0f&&c.baseSlot!=c.overlaySlot;
    r.noDetile=c.noDetile;r.weight=r.mixed?c.weight:0.0f;
    r.strength=r.mixed?u.materialParams.x:0.0f;
    if(!(r.strength>=0.0f&&r.strength<=8.0f))return false;
    if(!terrainMacroPrepareCombinedSlot(u,tex6,r.slotA,c,p,dx,dy,footprint,chartError,ma,r.a))return false;
    r.b=r.a;
    if(r.mixed&&!terrainMacroPrepareCombinedSlot(u,tex6,r.slotB,c,p,dx,dy,footprint,chartError,mb,r.b))return false;
    // Only the ACTUAL direct normalized height channels have a
    // continuity certificate. VT color/normal may still stream.
    // Paint-only blending does not sample the height channel.
    if(r.strength>0.0f&&(!blendHeightDirect||r.a.blendSlope<0.0f||r.b.blendSlope<0.0f))return false;
    float slope=max(r.a.slope,r.b.slope);
    if(r.strength>0.0f)
        slope+=(r.a.bound+r.b.bound)*0.174f*r.strength*(r.a.blendSlope+r.b.blendSlope);
    r.bound=max(r.a.bound,r.b.bound);
    if(!(r.bound>0.0f)||!terrainMacroCombinedFinite(slope))return false;
    r.toward=ma.view.xyz;
    float maxRay=1e6f;
    if(ma.view.w<=0.5f) {
        float3 toEye=eye-position;
        maxRay=length(toEye);
        if(!(maxRay>0.0f&&maxRay<1e20f))return false;
        r.toward=toEye/maxRay;
    }
    if(!macroFinite3(r.toward)||abs(dot(r.toward,r.toward)-1.0f)>0.001f)return false;
    float normalRay=dot(r.toward,n);
    if(!(normalRay>=0.6f))return false;
    // Height is world-Y relief over the local selected terrain plane.
    // The projected ray's rise is dot(ray,N)/N.y, not simply ray.y.
    r.rise=normalRay/n.y;
    float travelRate=length(r.toward.xz);
    // Keep the 18-step monotone fast path; otherwise require the
    // complete positive-ray amplitude envelope and a bounded search.
    r.monotone=r.rise>1.1f*slope*travelRate;
    r.search=float4(0.0f);
    if(r.monotone)r.limit=min(r.bound*1.0001f/r.rise,maxRay*0.99999f);
    else{
        // Allowance for local chart arithmetic/phase rounding, not a
        // substitute for a certified continuous normalized height source.
        float spatialError=4.0f*chartError+2e-6f/min(r.a.frequency,r.b.frequency);
        float error=r.bound*2e-6f+spatialError*slope+4.0f*chartError*r.rise;
        if(!macroPrepareBoundedRelief(r.bound,slope,r.rise,travelRate,maxRay,error,r.search))return false;
        r.limit=r.search.x;
    }
    if(!(r.limit>0.0f)||!terrainMacroCombinedFinite(r.limit))return false;
    float travel=travelRate*r.limit;
    float2 local=(p*100.0f+float2(u.origin.zw))/float(u.control.w);
    if(!macroFinite2(local))return false;
    float margin=(travel+footprint+chartError)/ (float(u.control.w)*0.01f);
    float2 frac=fract(local);
    if(!(margin<0.5f)||!all(frac>float2(margin))||
       !all(frac<float2(1.0f-margin)))return false;
    float2 ua=terrainMacroCombinedUV(r.a,p),ub=terrainMacroCombinedUV(r.b,p);
    // Keep every possible hit inside the same detailed PBR branch.
    if(max(abs(ua.x),abs(ua.y))+travel*r.a.frequency>=1024.0f||
       max(abs(ub.x),abs(ub.y))+travel*r.b.frequency>=1024.0f)return false;
    return true;
}
static float terrainMacroCombinedBilinear(texture2d_array<float,access::read> tex14,TerrainMacroCombinedSlot q,float2 uv) {
    float2 lattice=fract(uv)*float2(q.size)-0.5f;
    int2 cell=int2(floor(lattice));
    float2 f=fract(lattice);
    float h00=macroHeightTexel(tex14,uint(q.layer),cell,q.size,q.rawBound,1.0f);
    float h10=macroHeightTexel(tex14,uint(q.layer),cell+int2(1,0),q.size,q.rawBound,1.0f);
    float h01=macroHeightTexel(tex14,uint(q.layer),cell+int2(0,1),q.size,q.rawBound,1.0f);
    float h11=macroHeightTexel(tex14,uint(q.layer),cell+int2(1,1),q.size,q.rawBound,1.0f);
    return mix(mix(h00,h10,f.x),mix(h01,h11,f.x),f.y);
}
static float2 terrainMacroCombinedSlotHeight(texture2d_array<float,access::read> tex14,texture2d_array<float> tex5,sampler repeatSampler,TerrainMacroCombinedSlot q,
        uint slot,bool noDetile,bool needBlend,float2 p) {
    float2 uv=terrainMacroCombinedUV(q,p);
    float h=0.0f,blend=0.0f;
    for(int i=0;i<4;++i){
        TerrainVirtualTap t=terrainVirtualTap(q.anchor,uv,q.gx,q.gy,slot,noDetile,i);
        if(t.weight<=0.0f)continue;
        float tapHeight=terrainMacroCombinedBilinear(tex14,q,t.uv);
        h+=t.weight*clamp(tapHeight*q.amplitude,-q.bound,q.bound);
        if(needBlend)blend+=t.weight*tex5.sample(repeatSampler,t.uv,uint(q.pbrLayer),gradient2d(t.dx,t.dy)).r;
    }
    return float2(clamp(h,-q.bound,q.bound),clamp(blend,0.0f,1.0f));
}
static float terrainMacroCombinedField(texture2d_array<float,access::read> tex14,texture2d_array<float> tex5,sampler repeatSampler,TerrainMacroCombinedRay r,float2 p) {
    bool needBlend=r.strength>0.0f;
    float2 a=terrainMacroCombinedSlotHeight(tex14,tex5,repeatSampler,r.a,r.slotA,r.noDetile,needBlend,p);
    if(!r.mixed)return a.x;
    float2 b=terrainMacroCombinedSlotHeight(tex14,tex5,repeatSampler,r.b,r.slotB,r.noDetile,needBlend,p);
    float w=terrainControlHeightBlend(r.weight,a.y,b.y,r.strength);
    return clamp(mix(a.x,b.x,w),-r.bound,r.bound);
}
static MacroRayHit terrainMacroTraceCombined(texture2d_array<float,access::read> tex14,texture2d_array<float> tex5,sampler repeatSampler,TerrainMacroCombinedRay r,
        float3 position,float3 normal,float baseDepth,float4x4 viewProj,float depthZeroToOne) {
    MacroRayHit hit;
    hit.position=position;hit.normal=normal;hit.uv=position.xz;hit.depth=baseDepth;
    hit.hit=false;hit.grainHit=false;hit.traceComplete=true;hit.rayMetres=0.0f;
    hit.grainCell=int2(0);hit.localMetric=float2(0.0f);hit.localFootprint=0.0f;hit.visibility=0.0f;
    float f0=terrainMacroCombinedField(tex14,tex5,repeatSampler,r,position.xz);
    if(!terrainMacroCombinedFinite(f0)){hit.traceComplete=false;return hit;}
    if(r.monotone&&f0<=0.0f)return hit;
    float lo=0.0f,hi=r.limit;
    float fhi=terrainMacroCombinedField(tex14,tex5,repeatSampler,r,(position+r.toward*hi).xz)-r.rise*hi;
    if(!terrainMacroCombinedFinite(fhi)||fhi>0.0f){hit.traceComplete=false;return hit;}
    if(r.monotone){
        for(int i=0;i<18;++i){
            float mid=(lo+hi)*0.5f;
            if(mid<=lo||mid>=hi)break;
            float f=terrainMacroCombinedField(tex14,tex5,repeatSampler,r,(position+r.toward*mid).xz)-r.rise*mid;
            if(!terrainMacroCombinedFinite(f)){hit.traceComplete=false;return hit;}
            if(f>0.0f)lo=mid;else hi=mid;
        }
        if(hi-lo>r.limit*0.00001f){hit.traceComplete=false;return hit;}
    }else{
        MacroBoundedReliefSearch search;
        if(!macroBeginBoundedRelief(r.search,f0,fhi,search)){hit.traceComplete=false;return hit;}
        bool complete=false;
        for(int node=0;node<128;++node){
            float mid,witness;
            int action=macroStepBoundedRelief(search,mid,witness);
            if(action==2){lo=witness;hi=search.possibleUpper;complete=true;break;}
            if(action==3)return hit;
            if(action==4)break;
            if(action==0){
                float f=terrainMacroCombinedField(tex14,tex5,repeatSampler,r,(position+r.toward*mid).xz)-r.rise*mid;
                if(!macroSplitBoundedRelief(search,mid,f))break;
            }
        }
        if(!complete){hit.traceComplete=false;return hit;}
    }
    if(!(lo>0.0f))return hit;
    float3 hp=position+r.toward*lo;
    if(!macroFinite3(hp)||dot(hp-position,hp-position)<=0.0f)return hit;
    float4 clip=viewProj*float4(hp,1.0f);
    if(!macroFinite3(clip.xyz)||!terrainMacroCombinedFinite(clip.w)||!(clip.w>0.0f))return hit;
    float depth=clip.z/clip.w;
    if(depthZeroToOne<0.5f)depth=depth*0.5f+0.5f;
    if(!(depth>=0.0f&&depth<=baseDepth))return hit;
    hit.position=hp;hit.uv=hp.xz;hit.depth=depth;hit.hit=true;hit.rayMetres=lo;
    hit.visibility=1.0f;
    return hit;
}
)MSL";
#endif
} // namespace aiverse::render::shaders
