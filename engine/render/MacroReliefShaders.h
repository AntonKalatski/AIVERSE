#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"
// Continuous authored/normal-derived height on the existing analytic PBR permutation.
#include "MacroAnalyticShaders.h"
#include "MacroReliefGpu.h"

namespace aiverse::render::macro {
AIVERSE_WEB_CONSTEXPR_ANCHORED_SHADER_SOURCE(kHeightReliefGlsl, "// The full-resolution linear red channel represents signed metres:",
    R"GLSL(
uniform highp sampler2D tex13;
float macroHeightTexel(highp sampler2D heightTex,ivec2 cell,ivec2 size,float bound,float encoding) {
    // Traversal starts in [-1,size) and advances at most 64 cells;
    // bias into the nonnegative range before % (negative GLSL operands
    // have undefined results on some shader profiles).
    ivec2 p=(cell+size*64)%size;
    vec2 sampleRG=texelFetch(heightTex,p,0).rg;
    if(encoding<0.5)return (sampleRG.r*2.0-1.0)*bound;
    vec2 bytes=floor(sampleRG*255.0+0.5);
    float code=bytes.x*256.0+bytes.y-32768.0;
    return clamp(code,-32767.0,32767.0)*(bound/32767.0);
}

// Refine each texel-centred bilinear cell into a procedural lattice.
// The source height is exactly bilinear on every subcell. The additional
// deterministic height samples share vertices, so no tile-edge seams.
float macroFineHeight(highp sampler2D heightTex,ivec2 cell,ivec2 size,vec2 sub,
        float bound,float encoding,float amp,uint seed){
    if(amp<=0.0)return macroHeightTexel(heightTex,cell,size,bound,encoding);
    vec2 p=vec2(cell)/sub, b=floor(p), f=p-b;
    ivec2 i=ivec2(b),period=size*ivec2(sub);
    ivec2 id=(cell+period*64)%period;
    float h=mix(mix(macroHeightTexel(heightTex,i,size,bound,encoding),
                    macroHeightTexel(heightTex,i+ivec2(1,0),size,bound,encoding),f.x),
                mix(macroHeightTexel(heightTex,i+ivec2(0,1),size,bound,encoding),
                    macroHeightTexel(heightTex,i+ivec2(1,1),size,bound,encoding),f.x),f.y);
    return h*(1.0-amp/bound)+amp*macroRandom(seed,id,19u);
}
bool macroHeightAcceptRoot(float r,float start,float dt,float maxRay) {
    if(!(r>=-1e-5&&r<=1.00001))return false;
    float t=start+clamp(r,0.0,1.0)*dt;
    return t>0.0&&t<maxRay;
}
float macroHeightLastRoot(float a,float b,float c,float start,float dt,float maxRay) {
    float scale=max(abs(a),max(abs(b),abs(c)));
    if(!(scale>0.0))return -1.0;
    a/=scale;b/=scale;c/=scale;
    // The shader uses float; the CPU oracle uses double. Prefer the
    // stable quadratic form, including the near-linear case.
    if(abs(a)<=1e-7){
        if(abs(b)<=1e-7)return -1.0;
        float r=-c/b;
        return macroHeightAcceptRoot(r,start,dt,maxRay)?clamp(r,0.0,1.0):-1.0;
    }
    float disc=b*b-4.0*a*c;
    if(disc<0.0)return -1.0;
    float s=sqrt(disc),q=-0.5*(b+(b<0.0?-s:s));
    float r0=q==0.0?-b/(2.0*a):q/a;
    float r1=q==0.0?r0:c/q;
    float best=-1.0;
    if(macroHeightAcceptRoot(r0,start,dt,maxRay))best=clamp(r0,0.0,1.0);
    if(macroHeightAcceptRoot(r1,start,dt,maxRay))best=max(best,clamp(r1,0.0,1.0));
    return best;
}
MacroRayHit macroTraceHeight(vec3 position,vec3 normal,vec2 uv,
    vec3 dx,vec3 dy,vec2 ux,vec2 uy,vec3 eye,bool front,
    float baseDepth,mat4 viewProj,vec4 metric,vec4 relief,
    vec4 shape,vec4 view,float grainCell,bool denseAuthored,uint fineSeed,highp sampler2D heightTex) {
    MacroRayHit result;
    result.position=position;result.normal=normal;result.uv=uv;result.depth=baseDepth;result.hit=false;
    result.grainHit=false;result.traceComplete=true;result.rayMetres=0.0;
    result.grainCell=ivec2(0);result.localMetric=vec2(0.0);
    result.localFootprint=0.0;result.visibility=0.0;result.sunVisibility=1.0;
    bool fineChart=relief.x<0.5&&relief.y>=1.0;
    bool twoSided=fineChart&&shape.y>0.5;
    if((!front&&!twoSided)||!macroFinite3(position)||!macroFinite3(normal)||
       !macroFinite3(dx)||!macroFinite3(dy)||!macroFinite2(uv)||
       !macroFinite2(ux)||!macroFinite2(uy))return result;
    // Infer physical chart axes from screen derivatives. Only a locally
    // orthogonal, metrically calibrated chart is admitted by this reference.
    vec2 mx=ux*metric.xy,my=uy*metric.xy;
    float jac=mx.x*my.y-mx.y*my.x;
    float denom=max(length(mx)*length(my),1e-30);
    if(abs(jac)<denom*1e-4)return result;
    vec3 U=(dx*my.y-dy*mx.y)/jac,V=(dy*mx.x-dx*my.x)/jac;
    if(!macroFinite3(U)||!macroFinite3(V))return result;
    float tolerance=fineChart?0.25:macroChartTolerance(position,uv*metric.xy,mx,my,jac);
    if(abs(dot(U,U)-1.0)>tolerance||abs(dot(V,V)-1.0)>tolerance||
       abs(dot(U,V))>tolerance)return result;
    // Solve the actual deformed chart metric instead of discarding its shear.
    if(!fineChart){U=normalize(U);V=normalize(V-U*dot(U,V));}
    float uu=dot(U,U),vv=dot(V,V),uvDot=dot(U,V),gram=uu*vv-uvDot*uvDot;
    if(!(gram>0.4))return result;
    vec3 dualU=fineChart?(vv*U-uvDot*V)/gram:U;
    vec3 dualV=fineChart?(uu*V-uvDot*U)/gram:V;
    vec3 N=normalize(cross(U,V));
    if(!front)normal=-normal;
    if(dot(N,normal)<0.0)N=-N;
    if(dot(N,normal)<(fineChart?0.8:0.995))return result;
    vec3 toward=eye-position;
    float maxRay=1e6;
    if(view.w>0.5)toward=view.xyz;
    else {
        float distance=length(toward);
        if(distance<=0.0||distance>1e20)return result;
        toward=toward/distance;
        maxRay=distance;
    }
    vec3 dir=vec3(dot(toward,dualU),dot(toward,dualV),dot(toward,N));
    if(!macroFinite3(dir)||dir.z<=(denseAuthored?0.015:0.2))return result;

    // The full-resolution linear red channel represents signed metres:
    // h = (2*r-1)*bound. Use integer texels, not implicit sampler LOD.
    ivec2 size=textureSize(heightTex,0);
    if(any(lessThan(size,ivec2(2)))||any(greaterThan(size,ivec2(relief.x<0.5?2048:512))))return result;
    vec2 texels=vec2(size),pitchInv=texels/metric.xy;
    vec2 lattice=uv*texels;
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0)return result;
    float fp=max(max(length(mx),length(my)),
        max(abs(uv.x*metric.x),abs(uv.y*metric.y))*0.0000002384185791015625);
    float bound=relief.w;
    float fade=macroBoundedHeightFade(1.0-smoothstep(0.25,1.0,fp*max(pitchInv.x,pitchInv.y)),
        dir,bound,pitchInv,grainCell,denseAuthored);
    if(!(fade>0.0&&bound>0.0))return result;
    vec2 sub=vec2(1.0);
    float fineAmp=0.0;
    if(fineChart&&relief.z>0.0){
        vec2 requested=clamp(vec2(relief.y,shape.x),vec2(1.0),vec2(8.0));
        vec2 finePitch=pitchInv*requested;
        float fineFp=fp*max(finePitch.x,finePitch.y);
        float travel=bound*fade/dir.z*dot(abs(dir.xy),finePitch);
        // Fade amplitude before changing the traversal lattice. The
        // coarse height remains identical across the transition.
        fineAmp=relief.z*(1.0-smoothstep(0.25,1.0,fineFp))*
                         (1.0-smoothstep(44.0,58.0,travel));
        if(fineAmp>0.0)sub=requested;
    }
    vec2 x0=(fract(uv)*texels-0.5)*sub;
    pitchInv*=sub;
    vec2 delta=pitchInv*dir.xy;
    float heightFraction=relief.y<0.0?-1.0-relief.y:1.0;
    float limit=min(bound*heightFraction*fade/dir.z,maxRay);
    if(!(limit>0.0))return result;
    ivec2 cell=ivec2(floor(x0));
    if(delta.x<0.0&&x0.x==float(cell.x))cell.x-=1;
    if(delta.y<0.0&&x0.y==float(cell.y))cell.y-=1;
    float start=0.0,best=0.0;
    vec3 bestN=vec3(0.0,0.0,1.0);
    bool complete=false;
    for(int i=0;i<64;++i){
        float tx=delta.x==0.0?limit:(float(cell.x+(delta.x>0.0?1:0))-x0.x)/delta.x;
        float ty=delta.y==0.0?limit:(float(cell.y+(delta.y>0.0?1:0))-x0.y)/delta.y;
        float end=min(limit,min(tx,ty));
        if(end<start){result.traceComplete=false;return result;}
        float h00=macroFineHeight(heightTex,cell,size,sub,bound,relief.x,fineAmp,fineSeed);
        float h10=macroFineHeight(heightTex,cell+ivec2(1,0),size,sub,bound,relief.x,fineAmp,fineSeed);
        float h01=macroFineHeight(heightTex,cell+ivec2(0,1),size,sub,bound,relief.x,fineAmp,fineSeed);
        float h11=macroFineHeight(heightTex,cell+ivec2(1,1),size,sub,bound,relief.x,fineAmp,fineSeed);
        if(!macroFinite3(vec3(h00,h10,h01))||isnan(h11)||isinf(h11))return result;
        float a=h10-h00,b=h01-h00,c=h11-h10-h01+h00;
        float dt=end-start;
        vec2 f0=x0+delta*start-vec2(cell),e=delta*dt;
        if(dt>0.0){
            float r=macroHeightLastRoot(fade*c*e.x*e.y,
                fade*(a*e.x+b*e.y+c*(f0.x*e.y+f0.y*e.x))-dir.z*dt,
                fade*(h00+a*f0.x+b*f0.y+c*f0.x*f0.y)-dir.z*start,start,dt,maxRay);
            if(r>=0.0){
                float t=start+r*dt;
                if(t>best&&t<maxRay){
                    vec2 local=clamp(f0+e*r,vec2(0.0),vec2(1.0));
                    best=t;
                    bestN=normalize(vec3(-fade*(a+c*local.y)*pitchInv.x,
                        -fade*(b+c*local.x)*pitchInv.y,1.0));
                }
            }
        }
        if(end>=limit){complete=true;break;}
        if(tx<=end)cell.x+=delta.x>0.0?1:-1;
        if(ty<=end)cell.y+=delta.y>0.0?1:-1;
        start=end;
    }
    // Never publish a partial nearest hit when traversal exhausts its budget.
    if(!complete){result.traceComplete=false;return result;}
    if(!(best>0.0)||!macroFinite3(bestN))return result;
    vec3 offset=toward*best,hitPosition=position+offset;
    vec4 clip=viewProj*vec4(hitPosition,1.0);
    if(!macroFinite3(clip.xyz)||isnan(clip.w)||isinf(clip.w)||!(clip.w>0.0))return result;
    float depth=clip.z/clip.w;
    if(shape.z<0.5)depth=depth*0.5+0.5;
    if(!(depth>=0.0&&depth<=baseDepth))return result;
    result.position=hitPosition;
    result.normal=normalize(dualU*bestN.x+dualV*bestN.y+N*bestN.z);
    result.uv=uv+vec2(dot(offset,dualU),dot(offset,dualV))/metric.xy;
    result.depth=depth;result.hit=true;result.rayMetres=best;
    result.localFootprint=fp/max(0.05,dot(bestN,dir));
    result.visibility=fade;
    return result;
}
)GLSL");
// WebGL has no Metal backend; keep the source interface without its payload.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kHeightReliefMsl="";
#else
inline constexpr const char* kHeightReliefMsl=R"MSL(
float macroHeightTexel(texture2d<float> heightTex,int2 cell,int2 size,float bound,float encoding) {
    // Traversal starts in [-1,size) and advances at most 64 cells;
    // bias into the nonnegative range before % (negative GLSL operands
    // have undefined results on some shader profiles).
    int2 p=(cell+size*64)%size;
    float2 sampleRG=heightTex.read(uint2(p),0).rg;
    if(encoding<0.5f)return (sampleRG.r*2.0f-1.0f)*bound;
    float2 bytes=floor(sampleRG*255.0f+0.5f);
    float code=bytes.x*256.0f+bytes.y-32768.0f;
    return clamp(code,-32767.0f,32767.0f)*(bound/32767.0f);
}

// Refine each texel-centred bilinear cell into a procedural lattice.
// The source height is exactly bilinear on every subcell. The additional
// deterministic height samples share vertices, so no tile-edge seams.
float macroFineHeight(texture2d<float> heightTex,int2 cell,int2 size,float2 sub,
        float bound,float encoding,float amp,uint seed){
    if(amp<=0.0f)return macroHeightTexel(heightTex,cell,size,bound,encoding);
    float2 p=float2(cell)/sub, b=floor(p), f=p-b;
    int2 i=int2(b),period=size*int2(sub);
    int2 id=(cell+period*64)%period;
    float h=mix(mix(macroHeightTexel(heightTex,i,size,bound,encoding),
                    macroHeightTexel(heightTex,i+int2(1,0),size,bound,encoding),f.x),
                mix(macroHeightTexel(heightTex,i+int2(0,1),size,bound,encoding),
                    macroHeightTexel(heightTex,i+int2(1,1),size,bound,encoding),f.x),f.y);
    return h*(1.0f-amp/bound)+amp*macroRandom(seed,id,19u);
}
bool macroHeightAcceptRoot(float r,float start,float dt,float maxRay) {
    if(!(r>=-1e-5f&&r<=1.00001f))return false;
    float t=start+clamp(r,0.0f,1.0f)*dt;
    return t>0.0f&&t<maxRay;
}
float macroHeightLastRoot(float a,float b,float c,float start,float dt,float maxRay) {
    float scale=max(abs(a),max(abs(b),abs(c)));
    if(!(scale>0.0f))return -1.0f;
    a/=scale;b/=scale;c/=scale;
    // The shader uses float; the CPU oracle uses double. Prefer the
    // stable quadratic form, including the near-linear case.
    if(abs(a)<=1e-7f){
        if(abs(b)<=1e-7f)return -1.0f;
        float r=-c/b;
        return macroHeightAcceptRoot(r,start,dt,maxRay)?clamp(r,0.0f,1.0f):-1.0f;
    }
    float disc=b*b-4.0f*a*c;
    if(disc<0.0f)return -1.0f;
    float s=sqrt(disc),q=-0.5f*(b+(b<0.0f?-s:s));
    float r0=q==0.0f?-b/(2.0f*a):q/a;
    float r1=q==0.0f?r0:c/q;
    float best=-1.0f;
    if(macroHeightAcceptRoot(r0,start,dt,maxRay))best=clamp(r0,0.0f,1.0f);
    if(macroHeightAcceptRoot(r1,start,dt,maxRay))best=max(best,clamp(r1,0.0f,1.0f));
    return best;
}
MacroRayHit macroTraceHeight(float3 position,float3 normal,float2 uv,
    float3 dx,float3 dy,float2 ux,float2 uy,float3 eye,bool front,
    float baseDepth,float4x4 viewProj,float4 metric,float4 relief,
    float4 shape,float4 view,float grainCell,bool denseAuthored,uint fineSeed,texture2d<float> heightTex) {
    MacroRayHit result;
    result.position=position;result.normal=normal;result.uv=uv;result.depth=baseDepth;result.hit=false;
    result.grainHit=false;result.traceComplete=true;result.rayMetres=0.0f;
    result.grainCell=int2(0);result.localMetric=float2(0.0f);
    result.localFootprint=0.0f;result.visibility=0.0f;result.sunVisibility=1.0f;
    bool fineChart=relief.x<0.5f&&relief.y>=1.0f;
    bool twoSided=fineChart&&shape.y>0.5f;
    if((!front&&!twoSided)||!macroFinite3(position)||!macroFinite3(normal)||
       !macroFinite3(dx)||!macroFinite3(dy)||!macroFinite2(uv)||
       !macroFinite2(ux)||!macroFinite2(uy))return result;
    // Infer physical chart axes from screen derivatives. Only a locally
    // orthogonal, metrically calibrated chart is admitted by this reference.
    float2 mx=ux*metric.xy,my=uy*metric.xy;
    float jac=mx.x*my.y-mx.y*my.x;
    float denom=max(length(mx)*length(my),1e-30f);
    if(abs(jac)<denom*1e-4f)return result;
    float3 U=(dx*my.y-dy*mx.y)/jac,V=(dy*mx.x-dx*my.x)/jac;
    if(!macroFinite3(U)||!macroFinite3(V))return result;
    float tolerance=fineChart?0.25f:macroChartTolerance(position,uv*metric.xy,mx,my,jac);
    if(abs(dot(U,U)-1.0f)>tolerance||abs(dot(V,V)-1.0f)>tolerance||
       abs(dot(U,V))>tolerance)return result;
    // Solve the actual deformed chart metric instead of discarding its shear.
    if(!fineChart){U=normalize(U);V=normalize(V-U*dot(U,V));}
    float uu=dot(U,U),vv=dot(V,V),uvDot=dot(U,V),gram=uu*vv-uvDot*uvDot;
    if(!(gram>0.4f))return result;
    float3 dualU=fineChart?(vv*U-uvDot*V)/gram:U;
    float3 dualV=fineChart?(uu*V-uvDot*U)/gram:V;
    float3 N=normalize(cross(U,V));
    if(!front)normal=-normal;
    if(dot(N,normal)<0.0f)N=-N;
    if(dot(N,normal)<(fineChart?0.8f:0.995f))return result;
    float3 toward=eye-position;
    float maxRay=1e6f;
    if(view.w>0.5f)toward=view.xyz;
    else {
        float distance=length(toward);
        if(distance<=0.0f||distance>1e20f)return result;
        toward=toward/distance;
        maxRay=distance;
    }
    float3 dir=float3(dot(toward,dualU),dot(toward,dualV),dot(toward,N));
    if(!macroFinite3(dir)||dir.z<=(denseAuthored?0.015f:0.2f))return result;

    // The full-resolution linear red channel represents signed metres:
    // h = (2*r-1)*bound. Use integer texels, not implicit sampler LOD.
    int2 size=int2(heightTex.get_width(),heightTex.get_height());
    if(any(size<int2(2))||any(size>int2(relief.x<0.5f?2048:512)))return result;
    float2 texels=float2(size),pitchInv=texels/metric.xy;
    float2 lattice=uv*texels;
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0f)return result;
    float fp=max(max(length(mx),length(my)),
        max(abs(uv.x*metric.x),abs(uv.y*metric.y))*0.0000002384185791015625f);
    float bound=relief.w;
    float fade=macroBoundedHeightFade(1.0f-smoothstep(0.25f,1.0f,fp*max(pitchInv.x,pitchInv.y)),
        dir,bound,pitchInv,grainCell,denseAuthored);
    if(!(fade>0.0f&&bound>0.0f))return result;
    float2 sub=float2(1.0f);
    float fineAmp=0.0f;
    if(fineChart&&relief.z>0.0f){
        float2 requested=clamp(float2(relief.y,shape.x),float2(1.0f),float2(8.0f));
        float2 finePitch=pitchInv*requested;
        float fineFp=fp*max(finePitch.x,finePitch.y);
        float travel=bound*fade/dir.z*dot(abs(dir.xy),finePitch);
        // Fade amplitude before changing the traversal lattice. The
        // coarse height remains identical across the transition.
        fineAmp=relief.z*(1.0f-smoothstep(0.25f,1.0f,fineFp))*
                         (1.0f-smoothstep(44.0f,58.0f,travel));
        if(fineAmp>0.0f)sub=requested;
    }
    float2 x0=(fract(uv)*texels-0.5f)*sub;
    pitchInv*=sub;
    float2 delta=pitchInv*dir.xy;
    float heightFraction=relief.y<0.0?-1.0-relief.y:1.0;
    float limit=min(bound*heightFraction*fade/dir.z,maxRay);
    if(!(limit>0.0f))return result;
    int2 cell=int2(floor(x0));
    if(delta.x<0.0f&&x0.x==float(cell.x))cell.x-=1;
    if(delta.y<0.0f&&x0.y==float(cell.y))cell.y-=1;
    float start=0.0f,best=0.0f;
    float3 bestN=float3(0.0f,0.0f,1.0f);
    bool complete=false;
    for(int i=0;i<64;++i){
        float tx=delta.x==0.0f?limit:(float(cell.x+(delta.x>0.0f?1:0))-x0.x)/delta.x;
        float ty=delta.y==0.0f?limit:(float(cell.y+(delta.y>0.0f?1:0))-x0.y)/delta.y;
        float end=min(limit,min(tx,ty));
        if(end<start){result.traceComplete=false;return result;}
        float h00=macroFineHeight(heightTex,cell,size,sub,bound,relief.x,fineAmp,fineSeed);
        float h10=macroFineHeight(heightTex,cell+int2(1,0),size,sub,bound,relief.x,fineAmp,fineSeed);
        float h01=macroFineHeight(heightTex,cell+int2(0,1),size,sub,bound,relief.x,fineAmp,fineSeed);
        float h11=macroFineHeight(heightTex,cell+int2(1,1),size,sub,bound,relief.x,fineAmp,fineSeed);
        if(!all(isfinite(float4(h00,h10,h01,h11))))return result;
        float a=h10-h00,b=h01-h00,c=h11-h10-h01+h00;
        float dt=end-start;
        float2 f0=x0+delta*start-float2(cell),e=delta*dt;
        if(dt>0.0f){
            float r=macroHeightLastRoot(fade*c*e.x*e.y,
                fade*(a*e.x+b*e.y+c*(f0.x*e.y+f0.y*e.x))-dir.z*dt,
                fade*(h00+a*f0.x+b*f0.y+c*f0.x*f0.y)-dir.z*start,start,dt,maxRay);
            if(r>=0.0f){
                float t=start+r*dt;
                if(t>best&&t<maxRay){
                    float2 local=clamp(f0+e*r,float2(0.0f),float2(1.0f));
                    best=t;
                    bestN=normalize(float3(-fade*(a+c*local.y)*pitchInv.x,
                        -fade*(b+c*local.x)*pitchInv.y,1.0f));
                }
            }
        }
        if(end>=limit){complete=true;break;}
        if(tx<=end)cell.x+=delta.x>0.0f?1:-1;
        if(ty<=end)cell.y+=delta.y>0.0f?1:-1;
        start=end;
    }
    // Never publish a partial nearest hit when traversal exhausts its budget.
    if(!complete){result.traceComplete=false;return result;}
    if(!(best>0.0f)||!macroFinite3(bestN))return result;
    float3 offset=toward*best,hitPosition=position+offset;
    float4 clip=viewProj*float4(hitPosition,1.0f);
    if(!macroFinite3(clip.xyz)||!isfinite(clip.w)||!(clip.w>0.0f))return result;
    float depth=clip.z/clip.w;
    if(shape.z<0.5f)depth=depth*0.5f+0.5f;
    if(!(depth>=0.0f&&depth<=baseDepth))return result;
    result.position=hitPosition;
    result.normal=normalize(dualU*bestN.x+dualV*bestN.y+N*bestN.z);
    result.uv=uv+float2(dot(offset,dualU),dot(offset,dualV))/metric.xy;
    result.depth=depth;result.hit=true;result.rayMetres=best;
    result.localFootprint=fp/max(0.05f,dot(bestN,dir));
    result.visibility=fade;
    return result;
}
)MSL";
#endif

inline bool injectHeightReliefShaders(std::string& fs,std::string& msl,bool buildMsl) {
#if defined(__EMSCRIPTEN__)
    if(buildMsl)return false; // Unsupported backend; do not mutate sources.
#endif
    std::string g=fs,m;
    if(buildMsl)m=msl;
    if(!injectAnalyticShaders(g,m,buildMsl))return false;
    // Same depth output and source-gradient PBR sampling as the grain path.
    // Only the ray kernel and colour/normal interpretation differ.
    if(!replaceAppearanceAnchor(g,"void main() {",std::string(kHeightReliefGlsl)+"\nvoid main() {")||
       (buildMsl && !replaceAppearanceAnchor(m,"struct MacroAnalyticOut {",std::string(kHeightReliefMsl)+"\nstruct MacroAnalyticOut {"))||
       (buildMsl && !replaceAppearanceAnchor(m,"constant MacroAppearanceU& macroAppearance [[buffer(7)]],",
           "constant MacroAppearanceU& macroAppearance [[buffer(7)]],\n#if !defined(AIVERSE_ICB_PBR)\n                        texture2d<float> tex13 [[texture(13)]],\n#endif\n"))||
       !replaceAppearanceAnchor(g,"MacroRayHit macroHit = macroTraceGrains(","MacroRayHit macroHit = macroTraceHeight(")||
       (buildMsl && !replaceAppearanceAnchor(m,"MacroRayHit macroHit = macroTraceGrains(","MacroRayHit macroHit = macroTraceHeight("))||
       !replaceAppearanceAnchor(g,"macro_metric,macro_keys,macro_grain,macro_shape,macro_view,u_sunDir.xyz,macro_pigment.z,tex3,vec2(m_pbr.z,mod(m_misc.w,64.0)>=32.0?1.0:0.0));",
           "macro_metric,macro_grain,macro_shape,macro_view,macro_shape.w,macro_shape.w>0.0,macro_keys.x,tex13);")||
       (buildMsl && !replaceAppearanceAnchor(m,"macroAppearance.metric,macroAppearance.keys,\n        macroAppearance.grain,macroAppearance.shape,macroAppearance.view,f.sunDir.xyz,macroAppearance.pigment.z,tex3,s3,float2(m.pbr.z,fmod(m.misc.w,64.0f)>=32.0f?1.0f:0.0f));",
           "macroAppearance.metric,\n        macroAppearance.grain,macroAppearance.shape,macroAppearance.view,macroAppearance.shape.w,macroAppearance.shape.w>0.0f,macroAppearance.keys.x,tex13);"))||
       !replaceAppearanceAnchor(g,"macroGrainAlbedo(base.rgb,macroHit,macroMapDx,macroMapDy,macro_metric,macro_detail,macro_keys,macro_pigment)",
           "macroRefineAlbedo(base.rgb,macroHit.uv,macroMapDx,macroMapDy,macro_metric,macro_detail,macro_keys)")||
       (buildMsl && !replaceAppearanceAnchor(m,"macroGrainAlbedo(base.rgb,macroHit,macroMapDx,macroMapDy,macroAppearance.metric,macroAppearance.detail,macroAppearance.keys,macroAppearance.pigment)",
           "macroRefineAlbedo(base.rgb,macroHit.uv,macroMapDx,macroMapDy,macroAppearance.metric,macroAppearance.detail,macroAppearance.keys)"))||
       !replaceAppearanceAnchor(g,"if(macroHit.hit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,v_tan,macroHit.supportTangent),macroHit.normal);",
           "if(macro_grain.y>=1.0 && macroHit.hit) n=normalize(mix(n,macroHit.normal,macroHit.visibility));")||
       (buildMsl && !replaceAppearanceAnchor(m,"if(macroHit.hit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,in.tan,macroHit.supportTangent),macroHit.normal);",
           "if(macroAppearance.grain.y>=1.0f && macroHit.hit) n=normalize(mix(n,macroHit.normal,macroHit.visibility));")))return false;
    // CPU ICB uses the ordinary model PBR argument table at buffer 8.
    // The direct texture declaration is excluded in that permutation.
    if(buildMsl)m.insert(0,"#define AIVERSE_MACRO_MDI_HEIGHT 1\n");
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}

inline bool injectHeightReliefShaders(std::string& fs,std::string& msl) {
    return injectHeightReliefShaders(fs,msl,true);
}
inline bool injectHeightReliefGlsl(std::string& fs) {
    std::string unused;
    return injectHeightReliefShaders(fs,unused,false);
}

} // namespace aiverse::render::macro
