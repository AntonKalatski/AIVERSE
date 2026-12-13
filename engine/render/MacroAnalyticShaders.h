#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"
#include "MacroAnalytic.h"
#include "MacroCrystalShaders.h"
#include "MacroAppearanceShaders.h"
#include "SurfaceGBuffer.h"

namespace aiverse::render::macro {
AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kAnalyticGlslPrefix,
    R"GLSL(
struct MacroRayHit {
    vec3 position;
    vec3 normal, supportTangent;
    vec2 uv;
    float depth;
    bool hit;
    bool grainHit,traceComplete;
    float rayMetres;
    ivec2 grainCell;
    vec2 localMetric;
    float localFootprint, visibility, sunVisibility;
};
float macroRandom(uint seed,ivec2 cell,uint channel) {
    uint h=macroMix32(seed^macroMix32(uint(cell.x))^
           macroMix32(uint(cell.y)^0xa942d51bu)^macroMix32(channel));
    return float(h>>8u)*(1.0/16777215.0);
}
// The same visibility field drives relief depth, grain normals, pigment and sunlight.
// Unit axes reconstructed from neighbouring fragment values inherit the ULP of
// the unwrapped chart and world position. Convert that absolute error to the
// chart basis through its inverse Jacobian before checking metric calibration.
float macroChartTolerance(vec3 position,vec2 chart,vec2 mx,vec2 my,float jac){
    float magnitude=max(max(abs(chart.x),abs(chart.y)),max(max(abs(position.x),abs(position.y)),abs(position.z)));
    float uncertainty=4.0*0.00000011920928955078125*magnitude*
        (length(mx)+length(my))/max(abs(jac),1e-30);
    return clamp(0.02+uncertainty,0.02,0.25);
}
float macroViewAngleFade(float cosine){
    return smoothstep(0.2,0.6,cosine);
}
float macroBoundedHeightFade(float footprintFade,vec3 dir,float bound,vec2 pitchInv,float grainCell,bool denseAuthored){
    if(!(dir.z>(denseAuthored?0.015:0.2)))return 0.0;
    float fade=footprintFade*(denseAuthored?smoothstep(0.015,0.12,dir.z):macroViewAngleFade(dir.z));
    if(!(fade>0.0))return 0.0;
    vec2 travel=abs(dir.xy)*(bound*fade/dir.z);
    float scale=60.0/max(60.0,dot(travel,pitchInv));
    if(grainCell>0.0){
        float limit=8.0*grainCell;
        scale=min(scale,limit/max(limit,travel.x+travel.y));
    }
    return fade*scale;
}
float macroGrainVisibility(float minorRadius,float footprint,float viewCosine,uint grainLayout,bool authoredSubstrate){
    float pixels=2.0*minorRadius/max(footprint,1e-8);
    if(grainLayout==10u)return smoothstep(0.45,3.0,pixels)*smoothstep(0.015,0.12,viewCosine);
    if(authoredSubstrate&&grainLayout==2u)return smoothstep(0.45,3.0,pixels)*smoothstep(0.2,0.28,viewCosine);
    return smoothstep(2.0,8.0,pixels)*macroViewAngleFade(viewCosine);
}
float macroDenseHeightScale(uint grainLayout,vec3 dir,float heightCells,float substrateCells){
    if(grainLayout!=10u||heightCells<=0.0)return 1.0;
    float cap=(substrateCells>0.0?9.0:8.0)*dir.z/max(abs(dir.x)+abs(dir.y),1e-8);
    return clamp((cap-substrateCells)/heightCells,0.0,1.0);
}
float macroGrainEdgeWeight(float chord,float minorRadius,float footprint){
    float width=sqrt(min(1.0,2.0*max(footprint,1e-8)/max(minorRadius,1e-8)));
    return smoothstep(0.0,width,chord);
}
vec2 macroGrainRadii(uint seed,ivec2 cell,uint grainLayout,vec4 grain,vec4 shape){
    float t=macroRandom(seed,cell,3u);
    if(grainLayout>=4u)t=t*(2.0-t);
    float ru=0.5*mix(grain.y,grain.z,t)/grain.x;
    float aspectUpper=(grainLayout==5u||grainLayout==6u)?min(0.25,2.0*shape.x):1.0;
    return vec2(ru,ru*mix(shape.x,aspectUpper,macroRandom(seed,cell,4u)));
}
vec2 macroPackedJitter(uint seed,ivec2 cell,vec2 radii,vec2 axis){
    vec2 major=radii.x*axis,minor=radii.y*vec2(-axis.y,axis.x);
    vec2 extent=min(vec2(0.5),sqrt(major*major+minor*minor));
    return extent+(vec2(1.0)-2.0*extent)*vec2(macroRandom(seed,cell,1u),macroRandom(seed,cell,2u));
}
vec3 macroFacetNormal(uint plane){
    if(plane==0u)return vec3(0.8,0.0,0.6);
    if(plane==1u)return vec3(-0.8,0.0,0.6);
    if(plane==2u)return vec3(0.0,0.8,0.6);
    if(plane==3u)return vec3(0.0,-0.8,0.6);
    return vec3(0.0,0.0,1.0);
}
)GLSL");
AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kAnalyticGlslCrystal,
    R"GLSL(
bool macroCrystalHit(uint grainLayout,vec3 q,vec3 d,float minRay,float maxRay,uint seed,ivec2 cell,bool last,out MacroCrystalInterval best){
    return macroCrystalShapeHit(grainLayout,q,d,minRay,maxRay,
        0.82+0.10*macroRandom(seed,cell,12u),0.24+0.12*macroRandom(seed,cell,13u),last,best);
}
// Central cavity interval subtraction shared by primary and light rays.
bool macroPoreSolidInterval(vec3 q,vec3 d,inout float lo,inout float hi,bool last,out bool inner){
    inner=false;
    if(!(!isnan(lo)&&!isinf(lo))||!(!isnan(hi)&&!isinf(hi))||!(hi>lo))return false;
    float a=dot(d.xy,d.xy),b=dot(q.xy,d.xy),c=dot(q.xy,q.xy)-0.45*0.45;
    if(!(!isnan(a)&&!isinf(a))||!(!isnan(b)&&!isinf(b))||!(!isnan(c)&&!isinf(c)))return false;
    if(a==0.0)return c>=0.0;
    float disc=b*b-a*c;
    if(!(!isnan(disc)&&!isinf(disc)))return false;
    if(disc<=0.0)return true;
    float root=sqrt(disc),qr=-b-(b<0.0?-root:root);
    float h0=qr/a,h1=qr==0.0?(-b+root)/a:c/qr;
    if(!(!isnan(h0)&&!isinf(h0))||!(!isnan(h1)&&!isinf(h1)))return false;
    float holeLo=min(h0,h1),holeHi=max(h0,h1);
    if(holeHi<=lo||holeLo>=hi)return true;
    bool left=holeLo>lo,right=holeHi<hi;
    if(last&&right){lo=holeHi;return true;}
    if(left){hi=holeLo;inner=true;return true;}
    if(right){lo=holeHi;return true;}
    return false;
}
bool macroPoreExit(vec3 q,vec3 d,out float ray,out vec3 gradient,out float chord){
    float a=dot(d,d),b=dot(q,d),c=dot(q,q)-1.0,disc=b*b-a*c;
    if(!(!isnan(a)&&!isinf(a))||!(!isnan(b)&&!isinf(b))||!(!isnan(disc)&&!isinf(disc))||a<=0.0||disc<=0.0)return false;
    float root=sqrt(disc),lo=max(0.0,(-b-root)/a),hi=(-b+root)/a;
    if(d.z>1e-8)lo=max(lo,-q.z/d.z);
    else if(d.z < -1e-8)hi=min(hi,-q.z/d.z);
    else if(q.z<=0.0)return false;
    bool inner=false;
    if(!macroPoreSolidInterval(q,d,lo,hi,true,inner))return false;
    vec3 l=q+d*hi;
    if(!macroFinite3(l)||l.z<0.0)return false;
    ray=hi;gradient=inner?vec3(-l.xy,0.0):l;chord=(hi-lo)*sqrt(a);return true;
}
bool macroFacetedExit(vec3 q,vec3 d,uint seed,ivec2 cell,
        out float ray,out vec3 gradient,out float chord){
    float a=dot(d,d),b=dot(q,d),c=dot(q,q)-1.0,disc=b*b-a*c;
    if(!(!isnan(a)&&!isinf(a))||!(!isnan(b)&&!isinf(b))||!(!isnan(disc)&&!isinf(disc))||a<=0.0||disc<0.0)return false;
    float root=sqrt(disc),lo=(-b-root)/a,hi=(-b+root)/a;
    if(!(!isnan(lo)&&!isinf(lo))||!(!isnan(hi)&&!isinf(hi)))return false;
    bool facet=false;
    vec3 g=vec3(0.0);
    for(uint plane=0u;plane<5u;++plane){
        vec3 normal=macroFacetNormal(plane);
        float offset=plane==4u?0.72+0.24*macroRandom(seed,cell,11u):
            0.68+0.24*macroRandom(seed,cell,7u+plane);
        float distance=offset-dot(normal,q),speed=dot(normal,d);
        if(!(!isnan(distance)&&!isinf(distance))||!(!isnan(speed)&&!isinf(speed)))return false;
        if(abs(speed)<=1e-8){
            if(distance<0.0)return false;
        }else{
            float t=distance/speed;
            if(!(!isnan(t)&&!isinf(t)))return false;
            if(speed>0.0&&t<hi){hi=t;g=normal;facet=true;}
            else if(speed<0.0)lo=max(lo,t);
        }
        if(lo>hi)return false;
    }
    vec3 l=q+d*hi;
    if(!macroFinite3(l)||l.z<0.0||hi<0.0)return false;
    float upperLo=d.z>0.0?max(lo,-q.z/d.z):lo;
    chord=max(0.0,hi-upperLo)*sqrt(a);
    ray=hi;gradient=facet?g:l;return true;
}
#if defined(AIVERSE_MACRO_COMPOSITE)
bool macroAnchorHeight(highp sampler2D heightTex,vec2 uv,ivec2 size,float bound,out float height);
#endif
// Sample the canonical material site once per candidate. Chart axes already carry the
// inverse UV Jacobian and its parity. A shortest-arc rotation preserves seeded azimuth.
vec3 macroSiteNormal(highp sampler2D supportTex,vec2 normalOptions,vec2 uv,float h) {
    vec3 n=textureLod(supportTex,uv,0.0).xyz*2.0-1.0;
    if(normalOptions.y>0.5)n.z=sqrt(max(0.0,1.0-dot(n.xy,n.xy)));
    n.xy*=normalOptions.x;
    if(dot(n.xy,n.xy)<0.000032||n.z<=0.0)return vec3(0,0,1);
    n=normalize(n);
    // Keep the lateral sweep inside the enumerated margin, even on tall needles.
    float sine=min(length(n.xy),min(0.8,0.20/max(h,1e-6)));
    return vec3(normalize(n.xy)*sine,sqrt(max(0.0,1.0-sine*sine)));
}
vec3 macroSiteRotate(vec3 p,vec3 axis,float sign) {
    vec3 k=vec3(-axis.y,axis.x,0)*sign;
    return p+cross(k,p)+cross(k,cross(k,p))/(1.0+axis.z);
}
vec2 macroSiteScale(vec3 axis,float radius,float h,uint layoutId){
    // Intersect in a bounded rotated frame. The support functions of an
    // ellipsoid and of a crystal prism differ. Both stay within the original
    // broad-phase disk and depth envelope at every orientation.
    float sine=length(axis.xy);
    vec2 ellipse=vec2(max(radius,length(vec2(radius*axis.z,h*sine))),
                  length(vec2(radius*sine,h*axis.z)));
    vec2 prism=vec2(radius+h*sine,radius*sine+h*axis.z);
    return min(vec2(1),vec2(radius,h)/max(layoutId==8u||layoutId==9u?prism:ellipse,vec2(1e-8)));
}
// Intersect the actual upper grain solid along a short positive light segment.
bool macroMicroShadowEntry(vec3 q,vec3 d,float limit,uint seed,ivec2 cell,uint grainLayout,out float entry,out float chord){
    if(!(!isnan(limit)&&!isinf(limit))||limit<=0.002||!(!isnan(d.z)&&!isinf(d.z)))return false;
    if(grainLayout==8u||grainLayout==9u){
        MacroCrystalInterval hit;
        if(!macroCrystalHit(grainLayout,q,d,0.002,limit,seed,cell,false,hit))return false;
        entry=hit.lo;chord=(hit.hi-hit.lo)*length(d);return true;
    }
    float a=dot(d,d),b=dot(q,d),c=dot(q,q)-1.0,disc=b*b-a*c;
    if(!(!isnan(a)&&!isinf(a))||!(!isnan(b)&&!isinf(b))||!(!isnan(disc)&&!isinf(disc))||a<=0.0||disc<=0.0)return false;
    float root=sqrt(disc);
    float lo=max(0.002,(-b-root)/a),hi=min(limit,(-b+root)/a);
    if(d.z>1e-8)lo=max(lo,-q.z/d.z);else if(d.z < -1e-8)hi=min(hi,-q.z/d.z);else if(q.z<=0.0)return false;
    if(!(!isnan(lo)&&!isinf(lo))||!(!isnan(hi)&&!isinf(hi))||lo>=hi)return false;
    if(grainLayout==3u||grainLayout==4u||grainLayout==10u)for(uint plane=0u;plane<5u;++plane){
        vec3 normal=macroFacetNormal(plane);
        float offset=plane==4u?0.72+0.24*macroRandom(seed,cell,11u):
            0.68+0.24*macroRandom(seed,cell,7u+plane);
        float distance=offset-dot(normal,q),speed=dot(normal,d);
        if(!(!isnan(distance)&&!isinf(distance))||!(!isnan(speed)&&!isinf(speed)))return false;
        if(abs(speed)<=1e-8){
            if(distance<0.0)return false;
        }else{
            float t=distance/speed;
            if(!(!isnan(t)&&!isinf(t)))return false;
            if(speed>0.0)hi=min(hi,t);else lo=max(lo,t);
        }
        if(lo>=hi)return false;
    }
    bool inner=false;
    if(grainLayout==7u&&!macroPoreSolidInterval(q,d,lo,hi,false,inner))return false;
    entry=lo;chord=(hi-lo)*sqrt(a);return true;
}
// Fixed three-cell reach, <=32 candidates. Missing anchor or invalid
// window returns fully lit; never publish partial occlusion.
float macroMicroSunVisibility(vec2 frac,ivec2 origin,vec3 dir,float rayCells,
        bool grainHit,ivec2 ownCell,vec3 light,float strength,float fp,
        float ceiling,float hScale,highp sampler2D supportTex,vec2 normalOptions,uvec4 keys,vec4 grain,vec4 shape,vec4 metric
#if defined(AIVERSE_MACRO_COMPOSITE)
        ,highp sampler2D heightTex,ivec2 heightSize,float heightFade,float total
#endif
        ){
    keys.w&=255u; // local geometry grainLayout; coating lives in upper bytes
    if(strength<=0.0||!macroFinite3(light))return 1.0;
    float lightLen=length(light);
    if(!(!isnan(lightLen)&&!isinf(lightLen))||lightLen<=1e-6)return 1.0;
    light/=lightLen;
    float angle=smoothstep(0.12,0.25,light.z);
    if(angle<=0.0)return 1.0;
    vec3 start=vec3(frac,0.0)+dir*rayCells;
    if(!macroFinite3(start)||max(abs(start.x),abs(start.y))>64.0)return 1.0;
    float limit=min(3.0,(ceiling-start.z)/light.z);
    if(!(!isnan(limit)&&!isinf(limit))||limit<=0.002)return 1.0;
    vec2 shift=floor(start.xy);
    origin+=ivec2(shift);start.xy-=shift;
    vec2 travel=light.xy*limit;
#if defined(AIVERSE_MACRO_COMPOSITE)
    float inverseTravel=1.0/max(dot(travel,travel),1e-20);
#endif
    float radius=keys.w==10u?1.0:0.5;
    ivec2 lo=ivec2(floor(min(start.xy,start.xy+travel)-radius));
    ivec2 hi=ivec2(floor(max(start.xy,start.xy+travel)+radius));
    ivec2 span=hi-lo+ivec2(1);
    if(span.x*span.y>(keys.w==10u?64:32))return 1.0;
    float occlusion=0.0;
    for(int y=lo.y;y<=hi.y;++y)for(int x=lo.x;x<=hi.x;++x){
        ivec2 c=origin+ivec2(x,y);
        if(grainHit&&c.x==ownCell.x&&c.y==ownCell.y)continue;
        if(shape.y<1.0&&macroRandom(keys.x,c,0u)>=shape.y)continue;
        vec2 jitter=vec2(0.35)+0.3*vec2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
        float heightScale=1.0;
        vec2 axis=vec2(1.0,0.0);
        if(keys.w>=2u){
            jitter=vec2(0.08)+0.84*vec2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
            heightScale=0.55+0.45*macroRandom(keys.x,c,5u);
            if(keys.w==5u)axis=vec2(1.0,0.0);
            else if(keys.w==6u)axis=vec2(0.0,1.0);
            else{
                float rotation=6.28318530718*macroRandom(keys.x,c,6u);
                axis=vec2(cos(rotation),sin(rotation));
            }
        }
        vec2 grainRadii=macroGrainRadii(keys.x,c,keys.w,grain,shape);
        float ru=grainRadii.x,rv=grainRadii.y;
        if(ru<=1e-6||rv<=1e-6)continue;
        float visibleRadius=rv*(keys.w==7u?0.275:keys.w==9u?0.075:1.0);
        float grainFade=macroGrainVisibility(visibleRadius,fp,dir.z,keys.w,shape.w<0.0);
        if(grainFade<=0.0)continue;
        if(keys.w>=4u&&keys.w<10u)jitter=macroPackedJitter(keys.x,c,grainRadii,axis);
#if defined(AIVERSE_MACRO_COMPOSITE)
        vec2 lightCentre=vec2(float(x),float(y))+jitter-start.xy;
        vec2 lightSeparation=lightCentre-travel*clamp(dot(lightCentre,travel)*inverseTravel,0.0,1.0);
        if(dot(lightSeparation,lightSeparation)>ru*ru*1.00001)continue;
#endif
        float z=0.0,h=grain.w/grain.x*grainFade*heightScale*hScale;
#if defined(AIVERSE_MACRO_COMPOSITE)
        if(heightFade>0.0){
            float height=0.0;
            vec2 centreUv=(vec2(c)+jitter)*grain.x/metric.xy;
            if(!macroAnchorHeight(heightTex,centreUv,heightSize,shape.w,height))return 1.0;
            z=clamp(height*heightFade/grain.x,-total,total);
        }
        h=min(h,total-z);
#endif
        if(h<=1e-6||z+h<=start.z)continue;
        vec2 offset=start.xy-vec2(float(x),float(y))-jitter,perp=vec2(-axis.y,axis.x);
        vec3 support=macroSiteNormal(supportTex,normalOptions,(vec2(c)+jitter)*grain.x/metric.xy,h);
        vec2 sizeScale=macroSiteScale(support,max(ru,rv),h,keys.w);
        vec3 radii=vec3(ru,rv,h);
        vec3 local=macroSiteRotate(vec3(offset/sizeScale.x,(start.z-z)/sizeScale.y),support,-1.0);
        vec3 travelDir=macroSiteRotate(vec3(light.xy/sizeScale.x,light.z/sizeScale.y),support,-1.0);
        vec3 q=vec3(dot(local.xy,axis),dot(local.xy,perp),local.z)/radii;
        vec3 d=vec3(dot(travelDir.xy,axis),dot(travelDir.xy,perp),travelDir.z)/radii;
        float entry=0.0,chord=0.0;
        if(macroMicroShadowEntry(q,d,limit,keys.x,c,keys.w,entry,chord)){
            float weight=grainFade*macroGrainEdgeWeight(chord,visibleRadius,fp)*(1.0-smoothstep(2.5,3.0,entry));
            occlusion=max(occlusion,weight);
        }
    }
    return 1.0-strength*angle*occlusion;
}
)GLSL");
AIVERSE_WEB_CONSTEXPR_ANCHORED_SHADER_SOURCE(kAnalyticGlslTrace, "// Rotate the existing normal-map result from the source normal's frame",
    R"GLSL(MacroRayHit macroTraceGrains(vec3 position,vec3 normal,vec2 uv,
    vec3 dx,vec3 dy,vec2 ux,vec2 uy,vec3 eye,bool front,
    float baseDepth,mat4 viewProj,vec4 metric,uvec4 keys,vec4 grain,
    vec4 shape,vec4 view,vec3 sunDirection,float shadowStrength,highp sampler2D supportTex,vec2 normalOptions
#if defined(AIVERSE_MACRO_COMPOSITE)
    ,highp sampler2D heightTex,MacroRayHit substrate,float heightRange
#endif
    ) {
    keys.w&=255u; // local geometry grainLayout, not the full material word
    MacroRayHit result;
    result.position=position;result.normal=normal;result.uv=uv;result.depth=baseDepth;result.hit=false;
    result.grainHit=false;result.traceComplete=true;result.rayMetres=0.0;
#if defined(AIVERSE_MACRO_COMPOSITE)
    if(!substrate.traceComplete)return substrate;
#endif
    result.grainCell=ivec2(0);result.localMetric=vec2(0.0);
    result.localFootprint=0.0;result.visibility=0.0;result.sunVisibility=1.0;
#if defined(AIVERSE_MACRO_COMPOSITE)
    result=substrate;
#endif
    if(!front||!macroFinite3(position)||!macroFinite3(normal)||
       !macroFinite3(dx)||!macroFinite3(dy)||!macroFinite2(uv)||
       !macroFinite2(ux)||!macroFinite2(uy))return result;
    // Infer physical chart axes from screen derivatives. Only a locally
    // orthogonal, metrically calibrated chart is admitted by this reference.
    vec2 mx=ux*metric.xy,my=uy*metric.xy;
    float jac=mx.x*my.y-mx.y*my.x;
    float denom=max(length(mx)*length(my),1e-30);
    if(abs(jac)<denom*1e-4)return result;
    vec3 U=(dx*my.y-dy*mx.y)/jac,V=(dy*mx.x-dx*my.x)/jac;
    float tolerance=macroChartTolerance(position,uv*metric.xy,mx,my,jac);
    if(!macroFinite3(U)||!macroFinite3(V)||
       abs(dot(U,U)-1.0)>tolerance||abs(dot(V,V)-1.0)>tolerance||abs(dot(U,V))>tolerance)return result;
    U=normalize(U);
    V=normalize(V-U*dot(U,V));
    vec3 N=normalize(cross(U,V));
    if(dot(N,normal)<0.0)N=-N;
    if(dot(N,normal)<0.995)return result;
    vec3 toward=eye-position;
    float maxRay=1e6;
#if defined(AIVERSE_MACRO_COMPOSITE)
    // The substrate limit is expressed in metres; the grain ray is in cells.
    maxRay=1e6/grain.x;
#endif
    if(view.w>0.5)toward=view.xyz;
    else {
        float distance=length(toward);
        if(distance<=0.0||distance>1e20)return result;
        toward=toward/distance;
        maxRay=distance/grain.x;
    }
    vec3 dir=vec3(dot(toward,U),dot(toward,V),dot(toward,N));
    if(!macroFinite3(dir)||dir.z<=(keys.w==10u?0.015:0.2))return result;
    vec2 lattice=(uv*metric.xy)/grain.x;
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0)return result;
    float fp=max(max(length(mx),length(my))/grain.x,
        max(abs(lattice.x),abs(lattice.y))*0.0000002384185791015625);
    fp=max(fp,1e-8);
    float transverse=grain.z*((keys.w==5u||keys.w==6u)?min(0.25,2.0*shape.x):keys.w==7u?0.275:keys.w==9u?0.075:1.0);
    float fade=macroGrainVisibility(0.5*transverse/grain.x,fp,dir.z,keys.w,shape.w<0.0);
    float baseH=grain.w/grain.x*fade;
    if(baseH<=1e-6)return result;
    vec2 floored=floor(lattice),frac=lattice-floored;
    ivec2 origin=ivec2(floored);
    float best=result.rayMetres/grain.x;
    bool found=false;
    ivec2 lo=ivec2(-1),hi=ivec2(1);
    bool varied=keys.w>=2u;
    bool swept=varied||dir.z<0.6;
    float substrateEnvelope=0.0;
#if defined(AIVERSE_MACRO_COMPOSITE)
    // Bound the swept candidate rectangle BEFORE casting or tracing.
    // The full substrate is retained on exhaustion, never a partial winner.
    float total=abs(shape.w)/grain.x;
    ivec2 heightSize=textureSize(heightTex,0);
    if(heightSize.x<2||heightSize.y<2||heightSize.x>512||heightSize.y>512)return result;
    vec2 heightLattice=uv*vec2(heightSize);
    if(!macroFinite2(heightLattice)||max(abs(heightLattice.x),abs(heightLattice.y))>=1048576.0)return result;
    vec2 pitchInv=vec2(heightSize)/metric.xy;
    float chartFp=max(max(length(mx),length(my)),
        max(abs(uv.x*metric.x),abs(uv.y*metric.y))*0.0000002384185791015625);
    float heightFade=macroBoundedHeightFade(1.0-smoothstep(0.25,1.0,chartFp*max(pitchInv.x,pitchInv.y)),
        dir,abs(shape.w),pitchInv,grain.x,keys.w==10u&&shape.w<0.0);
    // Limit work to the faded height envelope plus the visible grain radius.
    substrateEnvelope=total*heightFade;swept=true;
#endif
    float hScale=macroDenseHeightScale(keys.w,dir,baseH,substrateEnvelope);
    baseH*=hScale;
    if(baseH<=1e-6)return result;
    float reachable=baseH;
#if defined(AIVERSE_MACRO_COMPOSITE)
    reachable=min(total,substrateEnvelope*(heightRange<0.0?-1.0-heightRange:1.0)+baseH);
#endif
    if(swept){
        float limit=min(maxRay,reachable/dir.z);
        vec2 travel=dir.xy*limit;
        if(!macroFinite2(travel)||max(abs(travel.x),abs(travel.y))>64.0)return result;
        float radius=keys.w==10u?1.0:0.5;
        lo=ivec2(floor(min(frac,frac+travel)-radius));
        hi=ivec2(floor(max(frac,frac+travel)+radius));
        ivec2 span=hi-lo+ivec2(1);
        if(span.x*span.y>64)return result;
    }
#if defined(AIVERSE_MACRO_COMPOSITE)
    vec2 projectedRay=dir.xy*min(maxRay,reachable/dir.z);
    float inverseLength=1.0/max(dot(projectedRay,projectedRay),1e-20);
#endif
    vec3 bestN=vec3(0.0,0.0,1.0);
    ivec2 bestCell=ivec2(0);
    vec2 bestLocal=vec2(0.0);
    float bestFootprint=0.0,bestVisibility=0.0;
    for(int y=lo.y;y<=hi.y;++y)for(int x=lo.x;x<=hi.x;++x){
        ivec2 c=origin+ivec2(x,y);
        if(shape.y<1.0&&macroRandom(keys.x,c,0u)>=shape.y)continue;
        vec2 jitter=vec2(0.35)+0.3*
            vec2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
        float heightScale=1.0;
        vec2 axis=vec2(1.0,0.0);
        if(varied){
            jitter=vec2(0.08)+0.84*vec2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
            heightScale=0.55+0.45*macroRandom(keys.x,c,5u);
            if(keys.w==5u)axis=vec2(1.0,0.0);
            else if(keys.w==6u)axis=vec2(0.0,1.0);
            else{
                float angle=6.28318530718*macroRandom(keys.x,c,6u);
                axis=vec2(cos(angle),sin(angle));
            }
        }
        vec2 grainRadii=macroGrainRadii(keys.x,c,keys.w,grain,shape);
        float ru=grainRadii.x,rv=grainRadii.y;
        if(ru<=1e-6||rv<=1e-6)continue;
        float visibleRadius=rv*(keys.w==7u?0.275:keys.w==9u?0.075:1.0);
        float grainFade=macroGrainVisibility(visibleRadius,fp,dir.z,keys.w,shape.w<0.0);
        if(grainFade<=0.0)continue;
        if(keys.w>=4u&&keys.w<10u)jitter=macroPackedJitter(keys.x,c,grainRadii,axis);
        vec2 centre=vec2(float(x),float(y))+jitter-frac;
#if defined(AIVERSE_MACRO_COMPOSITE)
        // Reject disks outside the swept segment before reading their height.
        vec2 nearest=projectedRay*clamp(dot(centre,projectedRay)*inverseLength,0.0,1.0);
        vec2 separation=centre-nearest;
        if(dot(separation,separation)>ru*ru*1.00001)continue;
#endif
        float z=0.0,h=grain.w/grain.x*grainFade*heightScale*hScale;
#if defined(AIVERSE_MACRO_COMPOSITE)
        if(heightFade>0.0){
            float height=0.0;
            // Stable canonical grain centre, never based on screen sample ID.
            vec2 centreUv=(vec2(c)+jitter)*grain.x/metric.xy;
            if(!macroAnchorHeight(heightTex,centreUv,heightSize,shape.w,height))return result;
            z=clamp(height*heightFade/grain.x,-total,total);
        }
        h=min(h,total-z);
#endif
        if(h<=1e-6||z+h<=0.0)continue;
        vec3 support=macroSiteNormal(supportTex,normalOptions,(vec2(c)+jitter)*grain.x/metric.xy,h);
        vec2 sizeScale=macroSiteScale(support,max(ru,rv),h,keys.w);
        vec3 radii=vec3(ru,rv,h);
        // The rim on the downslope side can lie below the anchor. Start
        // before its lowest possible chart Z, inside the original ray window.
        float below=max(ru,rv)*length(support.xy)*sizeScale.y;
        float originRay=(z-below)/dir.z;
        if(originRay>=maxRay)continue;
        vec3 local=macroSiteRotate(vec3((dir.xy*originRay-centre)/sizeScale.x,-below/sizeScale.y),support,-1.0);
        vec3 travelDir=macroSiteRotate(vec3(dir.xy/sizeScale.x,dir.z/sizeScale.y),support,-1.0);
        vec2 perp=vec2(-axis.y,axis.x);
        vec3 q=vec3(dot(local.xy,axis),dot(local.xy,perp),local.z)/radii;
        vec3 d=vec3(dot(travelDir.xy,axis),dot(travelDir.xy,perp),travelDir.z)/radii;
        float localT=0.0,chord=0.0;
        vec3 gradient=vec3(0.0);
        if(keys.w==3u||keys.w==4u||keys.w==10u){
            if(!macroFacetedExit(q,d,keys.x,c,localT,gradient,chord))continue;
        }else if(keys.w==7u){
            if(!macroPoreExit(q,d,localT,gradient,chord))continue;
        }else if(keys.w==8u||keys.w==9u){
            MacroCrystalInterval hit;
            if(!macroCrystalHit(keys.w,q,d,0.0,1e20,keys.x,c,true,hit))continue;
            localT=hit.hi;gradient=hit.exitNormal;chord=(hit.hi-hit.lo)*length(d);
        }else{
            float a=dot(d,d),b=dot(q,d),c0=dot(q,q)-1.0;
            float disc=b*b-a*c0;
            if(disc<0.0||a<=0.0)continue;
            float root=sqrt(disc);
            localT=(-b+root)/a;
            chord=max(0.0,localT-max(0.0,(-b-root)/a))*sqrt(a);
        }
        float t=originRay+localT;
        if(!(t>best&&t<maxRay))continue;
#if defined(AIVERSE_MACRO_COMPOSITE)
        if(t*dir.z>total*1.000001)continue;
#endif
        vec3 l=q+d*localT;
        vec3 n=normalize(((keys.w==3u||keys.w==4u||keys.w==10u||keys.w==7u||keys.w==8u||keys.w==9u)?gradient:l)/radii);
        if(varied)n=normalize(vec3(axis.x*n.x-axis.y*n.y,axis.y*n.x+axis.x*n.y,n.z));
        if(l.z<0.0)continue;
        n=macroSiteRotate(n,support,1.0);n.xy/=sizeScale.x;n.z/=sizeScale.y;n=normalize(n);
        if(!macroFinite3(n)||n.z<0.0)continue;
        float visibility=grainFade*macroGrainEdgeWeight(chord,visibleRadius,fp);
        if(visibility<=0.0)continue;
        found=true;best=t;bestVisibility=visibility;
        bestN=normalize(mix(vec3(0.0,0.0,1.0),n,visibility));
        result.supportTangent=support;
        bestCell=c;
        bestLocal=l.xy*radii.xy*grain.x;
        bestFootprint=fp*grain.x/max(0.05,dot(n,dir));
    }
    if(found){
    vec3 offset=toward*(best*grain.x);
    vec3 hitPosition=position+offset;
    vec4 clip=viewProj*vec4(hitPosition,1.0);
    if(!macroFinite3(clip.xyz)||isnan(clip.w)||isinf(clip.w)||!(clip.w>0.0))return result;
    float depth=clip.z/clip.w;
    if(shape.z<0.5)depth=depth*0.5+0.5;
    // Standard (near=0, far=1) depth only. Never remove base coverage.
    if(!(depth>=0.0&&depth<=baseDepth))return result;
    result.position=hitPosition;
    result.normal=normalize(U*bestN.x+V*bestN.y+N*bestN.z);
    result.uv=uv+vec2(dot(offset,U),dot(offset,V))/metric.xy;
    result.depth=depth;result.hit=true;result.grainHit=true;
    result.rayMetres=best*grain.x;
    result.grainCell=bestCell;result.localMetric=bestLocal;
    result.localFootprint=bestFootprint;result.visibility=bestVisibility;
    }
    if(shadowStrength>0.0){
        vec3 light=vec3(dot(sunDirection,U),dot(sunDirection,V),dot(sunDirection,N));
        result.sunVisibility=macroMicroSunVisibility(frac,origin,dir,result.rayMetres/grain.x,
            result.grainHit,result.grainCell,light,shadowStrength,fp,reachable,hScale,supportTex,normalOptions,keys,grain,shape,metric
#if defined(AIVERSE_MACRO_COMPOSITE)
            ,heightTex,heightSize,heightFade,total
#endif
        );
    }
    return result;
}
// Rotate the existing normal-map result from the source normal's frame
// onto the analytical grain normal. This preserves the source normal map
// instead of applying its slope a second time.
vec3 macroSiteShadingNormal(vec3 normal,vec4 tangent,vec3 support){
    vec3 t=normalize(tangent.xyz-normal*dot(normal,tangent.xyz));
    return normalize(t*support.x+cross(normal,t)*tangent.w*support.y+normal*support.z);
}
vec3 macroRotateNormal(vec3 mapped,vec3 source,vec3 grainNormal) {
    vec3 k=cross(source,grainNormal);
    return normalize(mapped+cross(k,mapped)+cross(k,cross(k,mapped))/
        max(1.0+dot(source,grainNormal),0.01));
}
// Stable grain-local pigment and finer field. The footprint is computed
// from the source chart and the actual grain normal, not differences of
// adjacent pixels that may have hit different grains.
vec3 macroGrainAlbedo(vec3 base,MacroRayHit hit,vec2 du,vec2 dv,
    vec4 metric,vec4 detail,uvec4 keys,vec4 pigment) {
    vec3 chart=macroRefineAlbedo(base,hit.uv,du,dv,metric,detail,keys);
    if(!hit.grainHit||detail.x<=0.0||pigment.x<=0.0||!macroFinite3(base)||
       min(base.x,min(base.y,base.z))<0.0||
       max(base.x,max(base.y,base.z))>1.0||
       !macroFinite2(hit.localMetric))return chart;
    uint seed=macroMix32(keys.x^macroMix32(uint(hit.grainCell.x))^
        macroMix32(uint(hit.grainCell.y)^0xa942d51bu)^macroMix32(0x6d696372u));
    uvec4 localKeys=keys;localKeys.x=seed;
    vec3 grainField=base;
    float footprint=hit.localFootprint;
    if(pigment.y<1.0)
        grainField=macroRefineAlbedo(base,hit.localMetric,vec2(footprint,0.0),
            vec2(0.0,footprint),vec4(1.0,1.0,metric.z,metric.w),detail,localKeys);
    float mono=macroHash(seed,ivec2(0),0u);
    vec3 tint=mix(vec3(mono),vec3(macroHash(seed,ivec2(0),1u),
        macroHash(seed,ivec2(0),2u),macroHash(seed,ivec2(0),3u)),detail.y);
    vec3 grainTint=base+min(base,vec3(1.0)-base)*tint*detail.x;
    return mix(chart,mix(grainField,grainTint,pigment.y),pigment.x*hit.visibility);
}
)GLSL");
inline const std::string kAnalyticGlsl=std::string(kAnalyticGlslPrefix)+kCrystalGlsl+
    kAnalyticGlslCrystal+kAnalyticGlslTrace;
// WebGL has no Metal backend; keep the source interface without its payload.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline const std::string kAnalyticMsl;
#else
inline const std::string kAnalyticMsl=std::string(R"MSL(
struct MacroRayHit {
    float3 position;
    float3 normal, supportTangent;
    float2 uv;
    float depth;
    bool hit;
    bool grainHit,traceComplete;
    float rayMetres;
    int2 grainCell;
    float2 localMetric;
    float localFootprint, visibility, sunVisibility;
};
float macroRandom(uint seed,int2 cell,uint channel) {
    uint h=macroMix32(seed^macroMix32(uint(cell.x))^
           macroMix32(uint(cell.y)^0xa942d51bu)^macroMix32(channel));
    return float(h>>8u)*(1.0f/16777215.0f);
}
// The same visibility field drives relief depth, grain normals, pigment and sunlight.
// Unit axes reconstructed from neighbouring fragment values inherit the ULP of
// the unwrapped chart and world position. Convert that absolute error to the
// chart basis through its inverse Jacobian before checking metric calibration.
float macroChartTolerance(float3 position,float2 chart,float2 mx,float2 my,float jac){
    float magnitude=max(max(abs(chart.x),abs(chart.y)),max(max(abs(position.x),abs(position.y)),abs(position.z)));
    float uncertainty=4.0f*0.00000011920928955078125f*magnitude*
        (length(mx)+length(my))/max(abs(jac),1e-30f);
    return clamp(0.02f+uncertainty,0.02f,0.25f);
}
float macroViewAngleFade(float cosine){
    return smoothstep(0.2f,0.6f,cosine);
}
float macroBoundedHeightFade(float footprintFade,float3 dir,float bound,float2 pitchInv,float grainCell,bool denseAuthored){
    if(!(dir.z>(denseAuthored?0.015f:0.2f)))return 0.0f;
    float fade=footprintFade*(denseAuthored?smoothstep(0.015f,0.12f,dir.z):macroViewAngleFade(dir.z));
    if(!(fade>0.0f))return 0.0f;
    float2 travel=abs(dir.xy)*(bound*fade/dir.z);
    float scale=60.0f/max(60.0f,dot(travel,pitchInv));
    if(grainCell>0.0f){
        float limit=8.0f*grainCell;
        scale=min(scale,limit/max(limit,travel.x+travel.y));
    }
    return fade*scale;
}
float macroGrainVisibility(float minorRadius,float footprint,float viewCosine,uint layout,bool authoredSubstrate){
    float pixels=2.0f*minorRadius/max(footprint,1e-8f);
    if(layout==10u)return smoothstep(0.45f,3.0f,pixels)*smoothstep(0.015f,0.12f,viewCosine);
    if(authoredSubstrate&&layout==2u)return smoothstep(0.45f,3.0f,pixels)*smoothstep(0.2f,0.28f,viewCosine);
    return smoothstep(2.0f,8.0f,pixels)*macroViewAngleFade(viewCosine);
}
float macroDenseHeightScale(uint layout,float3 dir,float heightCells,float substrateCells){
    if(layout!=10u||heightCells<=0.0f)return 1.0f;
    float cap=(substrateCells>0.0f?9.0f:8.0f)*dir.z/max(abs(dir.x)+abs(dir.y),1e-8f);
    return clamp((cap-substrateCells)/heightCells,0.0f,1.0f);
}
float macroGrainEdgeWeight(float chord,float minorRadius,float footprint){
    float width=sqrt(min(1.0f,2.0f*max(footprint,1e-8f)/max(minorRadius,1e-8f)));
    return smoothstep(0.0f,width,chord);
}
float2 macroGrainRadii(uint seed,int2 cell,uint layout,float4 grain,float4 shape){
    float t=macroRandom(seed,cell,3u);
    if(layout>=4u)t=t*(2.0f-t);
    float ru=0.5f*mix(grain.y,grain.z,t)/grain.x;
    float aspectUpper=(layout==5u||layout==6u)?min(0.25f,2.0f*shape.x):1.0f;
    return float2(ru,ru*mix(shape.x,aspectUpper,macroRandom(seed,cell,4u)));
}
float2 macroPackedJitter(uint seed,int2 cell,float2 radii,float2 axis){
    float2 major=radii.x*axis,minor=radii.y*float2(-axis.y,axis.x);
    float2 extent=min(float2(0.5f),sqrt(major*major+minor*minor));
    return extent+(float2(1.0f)-2.0f*extent)*float2(macroRandom(seed,cell,1u),macroRandom(seed,cell,2u));
}
float3 macroFacetNormal(uint plane){
    if(plane==0u)return float3(0.8f,0.0f,0.6f);
    if(plane==1u)return float3(-0.8f,0.0f,0.6f);
    if(plane==2u)return float3(0.0f,0.8f,0.6f);
    if(plane==3u)return float3(0.0f,-0.8f,0.6f);
    return float3(0.0f,0.0f,1.0f);
}
)MSL")+kCrystalMsl+R"MSL(
bool macroCrystalHit(uint layout,float3 q,float3 d,float minRay,float maxRay,uint seed,int2 cell,bool last,thread MacroCrystalInterval& best){
    return macroCrystalShapeHit(layout,q,d,minRay,maxRay,
        0.82f+0.10f*macroRandom(seed,cell,12u),0.24f+0.12f*macroRandom(seed,cell,13u),last,best);
}
// Central cavity interval subtraction shared by primary and light rays.
bool macroPoreSolidInterval(float3 q,float3 d,thread float& lo,thread float& hi,bool last,thread bool& inner){
    inner=false;
    if(!isfinite(lo)||!isfinite(hi)||!(hi>lo))return false;
    float a=dot(d.xy,d.xy),b=dot(q.xy,d.xy),c=dot(q.xy,q.xy)-0.45f*0.45f;
    if(!isfinite(a)||!isfinite(b)||!isfinite(c))return false;
    if(a==0.0f)return c>=0.0f;
    float disc=b*b-a*c;
    if(!isfinite(disc))return false;
    if(disc<=0.0f)return true;
    float root=sqrt(disc),qr=-b-(b<0.0f?-root:root);
    float h0=qr/a,h1=qr==0.0f?(-b+root)/a:c/qr;
    if(!isfinite(h0)||!isfinite(h1))return false;
    float holeLo=min(h0,h1),holeHi=max(h0,h1);
    if(holeHi<=lo||holeLo>=hi)return true;
    bool left=holeLo>lo,right=holeHi<hi;
    if(last&&right){lo=holeHi;return true;}
    if(left){hi=holeLo;inner=true;return true;}
    if(right){lo=holeHi;return true;}
    return false;
}
bool macroPoreExit(float3 q,float3 d,thread float& ray,thread float3& gradient,thread float& chord){
    float a=dot(d,d),b=dot(q,d),c=dot(q,q)-1.0f,disc=b*b-a*c;
    if(!isfinite(a)||!isfinite(b)||!isfinite(disc)||a<=0.0f||disc<=0.0f)return false;
    float root=sqrt(disc),lo=max(0.0,(-b-root)/a),hi=(-b+root)/a;
    if(d.z>1e-8)lo=max(lo,-q.z/d.z);
    else if(d.z < -1e-8)hi=min(hi,-q.z/d.z);
    else if(q.z<=0.0)return false;
    bool inner=false;
    if(!macroPoreSolidInterval(q,d,lo,hi,true,inner))return false;
    float3 l=q+d*hi;
    if(!macroFinite3(l)||l.z<0.0f)return false;
    ray=hi;gradient=inner?float3(-l.xy,0.0f):l;chord=(hi-lo)*sqrt(a);return true;
}
bool macroFacetedExit(float3 q,float3 d,uint seed,int2 cell,
        thread float& ray,thread float3& gradient,thread float& chord){
    float a=dot(d,d),b=dot(q,d),c=dot(q,q)-1.0f,disc=b*b-a*c;
    if(!isfinite(a)||!isfinite(b)||!isfinite(disc)||a<=0.0f||disc<0.0f)return false;
    float root=sqrt(disc),lo=(-b-root)/a,hi=(-b+root)/a;
    if(!isfinite(lo)||!isfinite(hi))return false;
    bool facet=false;
    float3 g=float3(0.0f);
    for(uint plane=0u;plane<5u;++plane){
        float3 normal=macroFacetNormal(plane);
        float offset=plane==4u?0.72f+0.24f*macroRandom(seed,cell,11u):
            0.68f+0.24f*macroRandom(seed,cell,7u+plane);
        float distance=offset-dot(normal,q),speed=dot(normal,d);
        if(!isfinite(distance)||!isfinite(speed))return false;
        if(abs(speed)<=1e-8f){
            if(distance<0.0f)return false;
        }else{
            float t=distance/speed;
            if(!isfinite(t))return false;
            if(speed>0.0f&&t<hi){hi=t;g=normal;facet=true;}
            else if(speed<0.0f)lo=max(lo,t);
        }
        if(lo>hi)return false;
    }
    float3 l=q+d*hi;
    if(!macroFinite3(l)||l.z<0.0f||hi<0.0f)return false;
    float upperLo=d.z>0.0f?max(lo,-q.z/d.z):lo;
    chord=max(0.0f,hi-upperLo)*sqrt(a);
    ray=hi;gradient=facet?g:l;return true;
}
#if defined(AIVERSE_MACRO_COMPOSITE)
bool macroAnchorHeight(texture2d<float> heightTex,float2 uv,int2 size,float bound,thread float& height);
#endif
// Sample the canonical material site once per candidate. Chart axes already carry the
// inverse UV Jacobian and its parity. A shortest-arc rotation preserves seeded azimuth.
float3 macroSiteNormal(texture2d<float> supportTex,sampler supportSampler,float2 normalOptions,float2 uv,float h) {
    float3 n=supportTex.sample(supportSampler,uv,level(0)).xyz*2.0-1.0;
    if(normalOptions.y>0.5)n.z=sqrt(max(0.0,1.0-dot(n.xy,n.xy)));
    n.xy*=normalOptions.x;
    if(dot(n.xy,n.xy)<0.000032||n.z<=0.0)return float3(0,0,1);
    n=normalize(n);
    // Keep the lateral sweep inside the enumerated margin, even on tall needles.
    float sine=min(length(n.xy),min(0.8,0.20/max(h,1e-6)));
    return float3(normalize(n.xy)*sine,sqrt(max(0.0,1.0-sine*sine)));
}
float3 macroSiteRotate(float3 p,float3 axis,float sign) {
    float3 k=float3(-axis.y,axis.x,0)*sign;
    return p+cross(k,p)+cross(k,cross(k,p))/(1.0+axis.z);
}
float2 macroSiteScale(float3 axis,float radius,float h,uint layoutId){
    // Intersect in a bounded rotated frame. The support functions of an
    // ellipsoid and of a crystal prism differ. Both stay within the original
    // broad-phase disk and depth envelope at every orientation.
    float sine=length(axis.xy);
    float2 ellipse=float2(max(radius,length(float2(radius*axis.z,h*sine))),
                  length(float2(radius*sine,h*axis.z)));
    float2 prism=float2(radius+h*sine,radius*sine+h*axis.z);
    return min(float2(1),float2(radius,h)/max(layoutId==8u||layoutId==9u?prism:ellipse,float2(1e-8)));
}
// Intersect the actual upper grain solid along a short positive light segment.
bool macroMicroShadowEntry(float3 q,float3 d,float limit,uint seed,int2 cell,uint layout,thread float& entry,thread float& chord){
    if(!isfinite(limit)||limit<=0.002f||!isfinite(d.z))return false;
    if(layout==8u||layout==9u){
        MacroCrystalInterval hit;
        if(!macroCrystalHit(layout,q,d,0.002f,limit,seed,cell,false,hit))return false;
        entry=hit.lo;chord=(hit.hi-hit.lo)*length(d);return true;
    }
    float a=dot(d,d),b=dot(q,d),c=dot(q,q)-1.0f,disc=b*b-a*c;
    if(!isfinite(a)||!isfinite(b)||!isfinite(disc)||a<=0.0f||disc<=0.0f)return false;
    float root=sqrt(disc);
    float lo=max(0.002,(-b-root)/a),hi=min(limit,(-b+root)/a);
    if(d.z>1e-8)lo=max(lo,-q.z/d.z);else if(d.z < -1e-8)hi=min(hi,-q.z/d.z);else if(q.z<=0.0)return false;
    if(!isfinite(lo)||!isfinite(hi)||lo>=hi)return false;
    if(layout==3u||layout==4u||layout==10u)for(uint plane=0u;plane<5u;++plane){
        float3 normal=macroFacetNormal(plane);
        float offset=plane==4u?0.72f+0.24f*macroRandom(seed,cell,11u):
            0.68f+0.24f*macroRandom(seed,cell,7u+plane);
        float distance=offset-dot(normal,q),speed=dot(normal,d);
        if(!isfinite(distance)||!isfinite(speed))return false;
        if(abs(speed)<=1e-8f){
            if(distance<0.0f)return false;
        }else{
            float t=distance/speed;
            if(!isfinite(t))return false;
            if(speed>0.0f)hi=min(hi,t);else lo=max(lo,t);
        }
        if(lo>=hi)return false;
    }
    bool inner=false;
    if(layout==7u&&!macroPoreSolidInterval(q,d,lo,hi,false,inner))return false;
    entry=lo;chord=(hi-lo)*sqrt(a);return true;
}
// Fixed three-cell reach, <=32 candidates. Missing anchor or invalid
// window returns fully lit; never publish partial occlusion.
float macroMicroSunVisibility(float2 frac,int2 origin,float3 dir,float rayCells,
        bool grainHit,int2 ownCell,float3 light,float strength,float fp,
        float ceiling,float hScale,texture2d<float> supportTex,sampler supportSampler,float2 normalOptions,uint4 keys,float4 grain,float4 shape,float4 metric
#if defined(AIVERSE_MACRO_COMPOSITE)
        ,texture2d<float> heightTex,int2 heightSize,float heightFade,float total
#endif
        ){
    keys.w&=255u; // local geometry layout; coating lives in upper bytes
    if(strength<=0.0f||!macroFinite3(light))return 1.0f;
    float lightLen=length(light);
    if(!isfinite(lightLen)||lightLen<=1e-6f)return 1.0f;
    light/=lightLen;
    float angle=smoothstep(0.12f,0.25f,light.z);
    if(angle<=0.0f)return 1.0f;
    float3 start=float3(frac,0.0f)+dir*rayCells;
    if(!macroFinite3(start)||max(abs(start.x),abs(start.y))>64.0f)return 1.0f;
    float limit=min(3.0f,(ceiling-start.z)/light.z);
    if(!isfinite(limit)||limit<=0.002f)return 1.0f;
    float2 shift=floor(start.xy);
    origin+=int2(shift);start.xy-=shift;
    float2 travel=light.xy*limit;
#if defined(AIVERSE_MACRO_COMPOSITE)
    float inverseTravel=1.0f/max(dot(travel,travel),1e-20f);
#endif
    float radius=keys.w==10u?1.0f:0.5f;
    int2 lo=int2(floor(min(start.xy,start.xy+travel)-radius));
    int2 hi=int2(floor(max(start.xy,start.xy+travel)+radius));
    int2 span=hi-lo+int2(1);
    if(span.x*span.y>(keys.w==10u?64:32))return 1.0f;
    float occlusion=0.0f;
    for(int y=lo.y;y<=hi.y;++y)for(int x=lo.x;x<=hi.x;++x){
        int2 c=origin+int2(x,y);
        if(grainHit&&c.x==ownCell.x&&c.y==ownCell.y)continue;
        if(shape.y<1.0f&&macroRandom(keys.x,c,0u)>=shape.y)continue;
        float2 jitter=float2(0.35f)+0.3f*float2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
        float heightScale=1.0f;
        float2 axis=float2(1.0f,0.0f);
        if(keys.w>=2u){
            jitter=float2(0.08f)+0.84f*float2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
            heightScale=0.55f+0.45f*macroRandom(keys.x,c,5u);
            if(keys.w==5u)axis=float2(1.0f,0.0f);
            else if(keys.w==6u)axis=float2(0.0f,1.0f);
            else{
                float rotation=6.28318530718f*macroRandom(keys.x,c,6u);
                axis=float2(cos(rotation),sin(rotation));
            }
        }
        float2 grainRadii=macroGrainRadii(keys.x,c,keys.w,grain,shape);
        float ru=grainRadii.x,rv=grainRadii.y;
        if(ru<=1e-6f||rv<=1e-6f)continue;
        float visibleRadius=rv*(keys.w==7u?0.275f:keys.w==9u?0.075f:1.0f);
        float grainFade=macroGrainVisibility(visibleRadius,fp,dir.z,keys.w,shape.w<0.0);
        if(grainFade<=0.0f)continue;
        if(keys.w>=4u&&keys.w<10u)jitter=macroPackedJitter(keys.x,c,grainRadii,axis);
#if defined(AIVERSE_MACRO_COMPOSITE)
        float2 lightCentre=float2(float(x),float(y))+jitter-start.xy;
        float2 lightSeparation=lightCentre-travel*clamp(dot(lightCentre,travel)*inverseTravel,0.0f,1.0f);
        if(dot(lightSeparation,lightSeparation)>ru*ru*1.00001f)continue;
#endif
        float z=0.0f,h=grain.w/grain.x*grainFade*heightScale*hScale;
#if defined(AIVERSE_MACRO_COMPOSITE)
        if(heightFade>0.0f){
            float height=0.0f;
            float2 centreUv=(float2(c)+jitter)*grain.x/metric.xy;
            if(!macroAnchorHeight(heightTex,centreUv,heightSize,shape.w,height))return 1.0f;
            z=clamp(height*heightFade/grain.x,-total,total);
        }
        h=min(h,total-z);
#endif
        if(h<=1e-6f||z+h<=start.z)continue;
        float2 offset=start.xy-float2(float(x),float(y))-jitter,perp=float2(-axis.y,axis.x);
        float3 support=macroSiteNormal(supportTex,supportSampler,normalOptions,(float2(c)+jitter)*grain.x/metric.xy,h);
        float2 sizeScale=macroSiteScale(support,max(ru,rv),h,keys.w);
        float3 radii=float3(ru,rv,h);
        float3 local=macroSiteRotate(float3(offset/sizeScale.x,(start.z-z)/sizeScale.y),support,-1.0);
        float3 travelDir=macroSiteRotate(float3(light.xy/sizeScale.x,light.z/sizeScale.y),support,-1.0);
        float3 q=float3(dot(local.xy,axis),dot(local.xy,perp),local.z)/radii;
        float3 d=float3(dot(travelDir.xy,axis),dot(travelDir.xy,perp),travelDir.z)/radii;
        float entry=0.0f,chord=0.0f;
        if(macroMicroShadowEntry(q,d,limit,keys.x,c,keys.w,entry,chord)){
            float weight=grainFade*macroGrainEdgeWeight(chord,visibleRadius,fp)*(1.0f-smoothstep(2.5f,3.0f,entry));
            occlusion=max(occlusion,weight);
        }
    }
    return 1.0f-strength*angle*occlusion;
}
)MSL" R"MSL(MacroRayHit macroTraceGrains(float3 position,float3 normal,float2 uv,
    float3 dx,float3 dy,float2 ux,float2 uy,float3 eye,bool front,
    float baseDepth,float4x4 viewProj,float4 metric,uint4 keys,float4 grain,
    float4 shape,float4 view,float3 sunDirection,float shadowStrength,texture2d<float> supportTex,sampler supportSampler,float2 normalOptions
#if defined(AIVERSE_MACRO_COMPOSITE)
    ,texture2d<float> heightTex,MacroRayHit substrate,float heightRange
#endif
    ) {
    keys.w&=255u; // local geometry layout, not the full material word
    MacroRayHit result;
    result.position=position;result.normal=normal;result.uv=uv;result.depth=baseDepth;result.hit=false;
    result.grainHit=false;result.traceComplete=true;result.rayMetres=0.0f;
#if defined(AIVERSE_MACRO_COMPOSITE)
    if(!substrate.traceComplete)return substrate;
#endif
    result.grainCell=int2(0);result.localMetric=float2(0.0f);
    result.localFootprint=0.0f;result.visibility=0.0f;result.sunVisibility=1.0f;
#if defined(AIVERSE_MACRO_COMPOSITE)
    result=substrate;
#endif
    if(!front||!macroFinite3(position)||!macroFinite3(normal)||
       !macroFinite3(dx)||!macroFinite3(dy)||!macroFinite2(uv)||
       !macroFinite2(ux)||!macroFinite2(uy))return result;
    // Infer physical chart axes from screen derivatives. Only a locally
    // orthogonal, metrically calibrated chart is admitted by this reference.
    float2 mx=ux*metric.xy,my=uy*metric.xy;
    float jac=mx.x*my.y-mx.y*my.x;
    float denom=max(length(mx)*length(my),1e-30f);
    if(abs(jac)<denom*1e-4f)return result;
    float3 U=(dx*my.y-dy*mx.y)/jac,V=(dy*mx.x-dx*my.x)/jac;
    float tolerance=macroChartTolerance(position,uv*metric.xy,mx,my,jac);
    if(!macroFinite3(U)||!macroFinite3(V)||
       abs(dot(U,U)-1.0f)>tolerance||abs(dot(V,V)-1.0f)>tolerance||abs(dot(U,V))>tolerance)return result;
    U=normalize(U);
    V=normalize(V-U*dot(U,V));
    float3 N=normalize(cross(U,V));
    if(dot(N,normal)<0.0f)N=-N;
    if(dot(N,normal)<0.995f)return result;
    float3 toward=eye-position;
    float maxRay=1e6f;
#if defined(AIVERSE_MACRO_COMPOSITE)
    // The substrate limit is expressed in metres; the grain ray is in cells.
    maxRay=1e6f/grain.x;
#endif
    if(view.w>0.5f)toward=view.xyz;
    else {
        float distance=length(toward);
        if(distance<=0.0f||distance>1e20f)return result;
        toward=toward/distance;
        maxRay=distance/grain.x;
    }
    float3 dir=float3(dot(toward,U),dot(toward,V),dot(toward,N));
    if(!macroFinite3(dir)||dir.z<=(keys.w==10u?0.015f:0.2f))return result;
    float2 lattice=(uv*metric.xy)/grain.x;
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0f)return result;
    float fp=max(max(length(mx),length(my))/grain.x,
        max(abs(lattice.x),abs(lattice.y))*0.0000002384185791015625f);
    fp=max(fp,1e-8f);
    float transverse=grain.z*((keys.w==5u||keys.w==6u)?min(0.25f,2.0f*shape.x):keys.w==7u?0.275f:keys.w==9u?0.075f:1.0f);
    float fade=macroGrainVisibility(0.5f*transverse/grain.x,fp,dir.z,keys.w,shape.w<0.0);
    float baseH=grain.w/grain.x*fade;
    if(baseH<=1e-6f)return result;
    float2 floored=floor(lattice),frac=lattice-floored;
    int2 origin=int2(floored);
    float best=result.rayMetres/grain.x;
    bool found=false;
    int2 lo=int2(-1),hi=int2(1);
    bool varied=keys.w>=2u;
    bool swept=varied||dir.z<0.6f;
    float substrateEnvelope=0.0f;
#if defined(AIVERSE_MACRO_COMPOSITE)
    // Bound the swept candidate rectangle BEFORE casting or tracing.
    // The full substrate is retained on exhaustion, never a partial winner.
    float total=abs(shape.w)/grain.x;
    int2 heightSize=int2(heightTex.get_width(),heightTex.get_height());
    if(heightSize.x<2||heightSize.y<2||heightSize.x>512||heightSize.y>512)return result;
    float2 heightLattice=uv*float2(heightSize);
    if(!macroFinite2(heightLattice)||max(abs(heightLattice.x),abs(heightLattice.y))>=1048576.0f)return result;
    float2 pitchInv=float2(heightSize)/metric.xy;
    float chartFp=max(max(length(mx),length(my)),
        max(abs(uv.x*metric.x),abs(uv.y*metric.y))*0.0000002384185791015625f);
    float heightFade=macroBoundedHeightFade(1.0f-smoothstep(0.25f,1.0f,chartFp*max(pitchInv.x,pitchInv.y)),
        dir,abs(shape.w),pitchInv,grain.x,keys.w==10u&&shape.w<0.0);
    // Limit work to the faded height envelope plus the visible grain radius.
    substrateEnvelope=total*heightFade;swept=true;
#endif
    float hScale=macroDenseHeightScale(keys.w,dir,baseH,substrateEnvelope);
    baseH*=hScale;
    if(baseH<=1e-6f)return result;
    float reachable=baseH;
#if defined(AIVERSE_MACRO_COMPOSITE)
    reachable=min(total,substrateEnvelope*(heightRange<0.0?-1.0-heightRange:1.0)+baseH);
#endif
    if(swept){
        float limit=min(maxRay,reachable/dir.z);
        float2 travel=dir.xy*limit;
        if(!macroFinite2(travel)||max(abs(travel.x),abs(travel.y))>64.0f)return result;
        float radius=keys.w==10u?1.0:0.5;
        lo=int2(floor(min(frac,frac+travel)-radius));
        hi=int2(floor(max(frac,frac+travel)+radius));
        int2 span=hi-lo+int2(1);
        if(span.x*span.y>64)return result;
    }
#if defined(AIVERSE_MACRO_COMPOSITE)
    float2 projectedRay=dir.xy*min(maxRay,reachable/dir.z);
    float inverseLength=1.0f/max(dot(projectedRay,projectedRay),1e-20f);
#endif
    float3 bestN=float3(0.0f,0.0f,1.0f);
    int2 bestCell=int2(0);
    float2 bestLocal=float2(0.0f);
    float bestFootprint=0.0f,bestVisibility=0.0f;
    for(int y=lo.y;y<=hi.y;++y)for(int x=lo.x;x<=hi.x;++x){
        int2 c=origin+int2(x,y);
        if(shape.y<1.0f&&macroRandom(keys.x,c,0u)>=shape.y)continue;
        float2 jitter=float2(0.35f)+0.3f*
            float2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
        float heightScale=1.0f;
        float2 axis=float2(1.0f,0.0f);
        if(varied){
            jitter=float2(0.08f)+0.84f*float2(macroRandom(keys.x,c,1u),macroRandom(keys.x,c,2u));
            heightScale=0.55f+0.45f*macroRandom(keys.x,c,5u);
            if(keys.w==5u)axis=float2(1.0f,0.0f);
            else if(keys.w==6u)axis=float2(0.0f,1.0f);
            else{
                float angle=6.28318530718f*macroRandom(keys.x,c,6u);
                axis=float2(cos(angle),sin(angle));
            }
        }
        float2 grainRadii=macroGrainRadii(keys.x,c,keys.w,grain,shape);
        float ru=grainRadii.x,rv=grainRadii.y;
        if(ru<=1e-6f||rv<=1e-6f)continue;
        float visibleRadius=rv*(keys.w==7u?0.275f:keys.w==9u?0.075f:1.0f);
        float grainFade=macroGrainVisibility(visibleRadius,fp,dir.z,keys.w,shape.w<0.0);
        if(grainFade<=0.0f)continue;
        if(keys.w>=4u&&keys.w<10u)jitter=macroPackedJitter(keys.x,c,grainRadii,axis);
        float2 centre=float2(float(x),float(y))+jitter-frac;
#if defined(AIVERSE_MACRO_COMPOSITE)
        // Reject disks outside the swept segment before reading their height.
        float2 nearest=projectedRay*clamp(dot(centre,projectedRay)*inverseLength,0.0f,1.0f);
        float2 separation=centre-nearest;
        if(dot(separation,separation)>ru*ru*1.00001f)continue;
#endif
        float z=0.0f,h=grain.w/grain.x*grainFade*heightScale*hScale;
#if defined(AIVERSE_MACRO_COMPOSITE)
        if(heightFade>0.0f){
            float height=0.0f;
            // Stable canonical grain centre, never based on screen sample ID.
            float2 centreUv=(float2(c)+jitter)*grain.x/metric.xy;
            if(!macroAnchorHeight(heightTex,centreUv,heightSize,shape.w,height))return result;
            z=clamp(height*heightFade/grain.x,-total,total);
        }
        h=min(h,total-z);
#endif
        if(h<=1e-6f||z+h<=0.0f)continue;
        float3 support=macroSiteNormal(supportTex,supportSampler,normalOptions,(float2(c)+jitter)*grain.x/metric.xy,h);
        float2 sizeScale=macroSiteScale(support,max(ru,rv),h,keys.w);
        float3 radii=float3(ru,rv,h);
        // The rim on the downslope side can lie below the anchor. Start
        // before its lowest possible chart Z, inside the original ray window.
        float below=max(ru,rv)*length(support.xy)*sizeScale.y;
        float originRay=(z-below)/dir.z;
        if(originRay>=maxRay)continue;
        float3 local=macroSiteRotate(float3((dir.xy*originRay-centre)/sizeScale.x,-below/sizeScale.y),support,-1.0);
        float3 travelDir=macroSiteRotate(float3(dir.xy/sizeScale.x,dir.z/sizeScale.y),support,-1.0);
        float2 perp=float2(-axis.y,axis.x);
        float3 q=float3(dot(local.xy,axis),dot(local.xy,perp),local.z)/radii;
        float3 d=float3(dot(travelDir.xy,axis),dot(travelDir.xy,perp),travelDir.z)/radii;
        float localT=0.0f,chord=0.0f;
        float3 gradient=float3(0.0f);
        if(keys.w==3u||keys.w==4u||keys.w==10u){
            if(!macroFacetedExit(q,d,keys.x,c,localT,gradient,chord))continue;
        }else if(keys.w==7u){
            if(!macroPoreExit(q,d,localT,gradient,chord))continue;
        }else if(keys.w==8u||keys.w==9u){
            MacroCrystalInterval hit;
            if(!macroCrystalHit(keys.w,q,d,0.0f,1e20f,keys.x,c,true,hit))continue;
            localT=hit.hi;gradient=hit.exitNormal;chord=(hit.hi-hit.lo)*length(d);
        }else{
            float a=dot(d,d),b=dot(q,d),c0=dot(q,q)-1.0f;
            float disc=b*b-a*c0;
            if(disc<0.0f||a<=0.0f)continue;
            float root=sqrt(disc);
            localT=(-b+root)/a;
            chord=max(0.0f,localT-max(0.0f,(-b-root)/a))*sqrt(a);
        }
        float t=originRay+localT;
        if(!(t>best&&t<maxRay))continue;
#if defined(AIVERSE_MACRO_COMPOSITE)
        if(t*dir.z>total*1.000001f)continue;
#endif
        float3 l=q+d*localT;
        float3 n=normalize(((keys.w==3u||keys.w==4u||keys.w==10u||keys.w==7u||keys.w==8u||keys.w==9u)?gradient:l)/radii);
        if(varied)n=normalize(float3(axis.x*n.x-axis.y*n.y,axis.y*n.x+axis.x*n.y,n.z));
        if(l.z<0.0)continue;
        n=macroSiteRotate(n,support,1.0);n.xy/=sizeScale.x;n.z/=sizeScale.y;n=normalize(n);
        if(!macroFinite3(n)||n.z<0.0f)continue;
        float visibility=grainFade*macroGrainEdgeWeight(chord,visibleRadius,fp);
        if(visibility<=0.0f)continue;
        found=true;best=t;bestVisibility=visibility;
        bestN=normalize(mix(float3(0.0f,0.0f,1.0f),n,visibility));
        result.supportTangent=support;
        bestCell=c;
        bestLocal=l.xy*radii.xy*grain.x;
        bestFootprint=fp*grain.x/max(0.05f,dot(n,dir));
    }
    if(found){
    float3 offset=toward*(best*grain.x);
    float3 hitPosition=position+offset;
    float4 clip=viewProj*float4(hitPosition,1.0f);
    if(!macroFinite3(clip.xyz)||!isfinite(clip.w)||!(clip.w>0.0f))return result;
    float depth=clip.z/clip.w;
    if(shape.z<0.5f)depth=depth*0.5f+0.5f;
    // Standard (near=0, far=1) depth only. Never remove base coverage.
    if(!(depth>=0.0f&&depth<=baseDepth))return result;
    result.position=hitPosition;
    result.normal=normalize(U*bestN.x+V*bestN.y+N*bestN.z);
    result.uv=uv+float2(dot(offset,U),dot(offset,V))/metric.xy;
    result.depth=depth;result.hit=true;result.grainHit=true;
    result.rayMetres=best*grain.x;
    result.grainCell=bestCell;result.localMetric=bestLocal;
    result.localFootprint=bestFootprint;result.visibility=bestVisibility;
    }
    if(shadowStrength>0.0f){
        float3 light=float3(dot(sunDirection,U),dot(sunDirection,V),dot(sunDirection,N));
        result.sunVisibility=macroMicroSunVisibility(frac,origin,dir,result.rayMetres/grain.x,
            result.grainHit,result.grainCell,light,shadowStrength,fp,reachable,hScale,supportTex,supportSampler,normalOptions,keys,grain,shape,metric
#if defined(AIVERSE_MACRO_COMPOSITE)
            ,heightTex,heightSize,heightFade,total
#endif
        );
    }
    return result;
}
// Rotate the existing normal-map result from the source normal's frame
// onto the analytical grain normal. This preserves the source normal map
// instead of applying its slope a second time.
float3 macroSiteShadingNormal(float3 normal,float4 tangent,float3 support){
    float3 t=normalize(tangent.xyz-normal*dot(normal,tangent.xyz));
    return normalize(t*support.x+cross(normal,t)*tangent.w*support.y+normal*support.z);
}
float3 macroRotateNormal(float3 mapped,float3 source,float3 grainNormal) {
    float3 k=cross(source,grainNormal);
    return normalize(mapped+cross(k,mapped)+cross(k,cross(k,mapped))/
        max(1.0f+dot(source,grainNormal),0.01f));
}
// Stable grain-local pigment and finer field. The footprint is computed
// from the source chart and the actual grain normal, not differences of
// adjacent pixels that may have hit different grains.
float3 macroGrainAlbedo(float3 base,MacroRayHit hit,float2 du,float2 dv,
    float4 metric,float4 detail,uint4 keys,float4 pigment) {
    float3 chart=macroRefineAlbedo(base,hit.uv,du,dv,metric,detail,keys);
    if(!hit.grainHit||detail.x<=0.0f||pigment.x<=0.0f||!macroFinite3(base)||
       min(base.x,min(base.y,base.z))<0.0f||
       max(base.x,max(base.y,base.z))>1.0f||
       !macroFinite2(hit.localMetric))return chart;
    uint seed=macroMix32(keys.x^macroMix32(uint(hit.grainCell.x))^
        macroMix32(uint(hit.grainCell.y)^0xa942d51bu)^macroMix32(0x6d696372u));
    uint4 localKeys=keys;localKeys.x=seed;
    float3 grainField=base;
    float footprint=hit.localFootprint;
    if(pigment.y<1.0f)
        grainField=macroRefineAlbedo(base,hit.localMetric,float2(footprint,0.0f),
            float2(0.0f,footprint),float4(1.0f,1.0f,metric.z,metric.w),detail,localKeys);
    float mono=macroHash(seed,int2(0),0u);
    float3 tint=mix(float3(mono),float3(macroHash(seed,int2(0),1u),
        macroHash(seed,int2(0),2u),macroHash(seed,int2(0),3u)),detail.y);
    float3 grainTint=base+min(base,float3(1.0f)-base)*tint*detail.x;
    return mix(chart,mix(grainField,grainTint,pigment.y),pigment.x*hit.visibility);
}
)MSL";
#endif

inline void replaceAnalyticTail(std::string& text,size_t from,std::string_view old,
                                std::string_view next) {
    while((from=text.find(old,from))!=std::string::npos){
        // Keep v_uv2 / in.uv2 (lightmap varyings) distinct from primary UV.
        if(from+old.size()<text.size()&&gbuffer::detail::identifierChar(text[from+old.size()])){
            from+=old.size();continue;
        }
        text.replace(from,old.size(),next);from+=next.size();
    }
}

// Rewrite every fragment return (including conditional early returns) to
// publish the initialized base depth or the valid analytical hit depth.
// This variant is mutually exclusive with the separate MRT return ABI.
inline bool analyticMslDepthOutput(std::string& m) {
    constexpr std::string_view entry="fragment float4 fs_main(";
    const auto at=m.find(entry);
    if(at==std::string::npos)return false;
    const auto open=m.find(") {",at);
    if(open==std::string::npos)return false;
    const auto end=gbuffer::detail::matchingBrace(m,open+2);
    if(end==std::string::npos)return false;
    std::string body=m.substr(open+3,end-open-3),out;
    out.reserve(body.size()+2048);
    out+="\n    float macroDepth = in.pos.z;\n";
    for(size_t i=0;i<body.size();){
        if(body.compare(i,2,"//")==0){
            auto e=body.find('\n',i);if(e==std::string::npos)e=body.size();
            out.append(body,i,e-i);i=e;continue;
        }
        if(body.compare(i,2,"/*")==0){
            auto e=body.find("*/",i+2);if(e==std::string::npos)return false;
            e+=2;out.append(body,i,e-i);i=e;continue;
        }
        if(body.compare(i,6,"return")==0&&
           (i==0||!gbuffer::detail::identifierChar(body[i-1]))&&
           (i+6==body.size()||!gbuffer::detail::identifierChar(body[i+6]))){
            const auto semi=body.find(';',i+6);
            if(semi==std::string::npos)return false;
            auto expr=body.substr(i+6,semi-i-6);
            if(expr.find_first_not_of(" \t\r\n")==std::string::npos)return false;
            out+="{ MacroAnalyticOut macroOut; macroOut.color = ("+expr+
                "); macroOut.depth = macroDepth; return macroOut; }";
            i=semi+1;continue;
        }
        out+=body[i++];
    }
    m.replace(open+3,end-open-3,out);
    m.replace(at,entry.size(),"fragment MacroAnalyticOut fs_main(");
    m.insert(at,"struct MacroAnalyticOut { float4 color [[color(0)]]; float depth [[depth(any)]]; };\n");
    return true;
}

inline bool injectAnalyticShaders(std::string& fs,std::string& msl,bool buildMsl) {
#if defined(__EMSCRIPTEN__)
    if(buildMsl)return false; // Unsupported backend; do not mutate sources.
#endif
    if(fs.find("macroTraceGrains")!=std::string::npos||(buildMsl && msl.find("macroTraceGrains")!=std::string::npos))return false;
    std::string g=fs,m;
    if(buildMsl)m=msl;
    if(!injectAppearanceShaders(g,m,buildMsl))return false;
    if(!replaceAppearanceAnchor(g,"uvec4 macro_keys; };",
           "uvec4 macro_keys; vec4 macro_grain; vec4 macro_shape; vec4 macro_view; vec4 macro_pigment; };")||
       (buildMsl && !replaceAppearanceAnchor(m,"uint4 keys; };",
           "uint4 keys; float4 grain,shape,view,pigment; };"))||
       !replaceAppearanceAnchor(g,"void main() {",std::string(kAnalyticGlsl)+"\nvoid main() {\n    gl_FragDepth = gl_FragCoord.z;")||
       (buildMsl && !replaceAppearanceAnchor(m,"fragment float4 fs_main(",std::string(kAnalyticMsl)+"\nfragment float4 fs_main(")))return false;
    // Evaluate source derivatives BEFORE substituting the hit UV/position.
    constexpr std::string_view ga="    vec2 opticalUv = v_uv;";
    constexpr std::string_view ma="    float2 opticalUv = in.uv;";
    const auto gp=g.find(ga),mp=buildMsl?m.find(ma):std::string::npos;
    if(gp==std::string::npos||(buildMsl&&mp==std::string::npos))return false;
    replaceAnalyticTail(g,gp,"v_wpos","macroHit.position");
    replaceAnalyticTail(g,gp,"v_uv","macroHit.uv");
    if(buildMsl){
        replaceAnalyticTail(m,mp,"in.wpos","macroHit.position");
        replaceAnalyticTail(m,mp,"in.uv","macroHit.uv");
    }
    g.insert(gp,R"GLSL(    vec2 macroUvDx=dFdx(v_uv),macroUvDy=dFdy(v_uv);
    MacroRayHit macroHit = macroTraceGrains(v_wpos,normalize(v_nrm),v_uv,
        dFdx(v_wpos),dFdy(v_wpos),macroUvDx,macroUvDy,u_camPos.xyz,gl_FrontFacing,
        gl_FragCoord.z,u_viewProj,macro_metric,macro_keys,macro_grain,macro_shape,macro_view,u_sunDir.xyz,macro_pigment.z,tex3,vec2(m_pbr.z,mod(m_misc.w,64.0)>=32.0?1.0:0.0));
    gl_FragDepth = macroHit.depth;
    float macroChartFp=max(length(macroUvDx*macro_metric.xy),length(macroUvDy*macro_metric.xy));
    float macroStretch=macroHit.hit?max(1.0,macroHit.localFootprint/max(macroChartFp,1e-20)):1.0;
    vec2 macroMapDx=macroUvDx*macroStretch,macroMapDy=macroUvDy*macroStretch;
    // The distant base is a filtered mineral aggregate. On a resolved
    // dense grain, use its averaged base pigment instead of magnifying
    // the unrelated texel-scale proxy grains on its facets.
    float macroColorStretch=macroStretch;
    if((macro_keys.w&255u)==10u&&macroHit.grainHit)
        macroColorStretch=max(macroStretch,mix(1.0,min(16384.0,1.5*macro_grain.z/max(macroChartFp,1e-12)),macroHit.visibility));
    vec2 macroColorDx=macroUvDx*macroColorStretch,macroColorDy=macroUvDy*macroColorStretch;
)GLSL");
    if(buildMsl)m.insert(mp,R"MSL(    float2 macroUvDx=dfdx(in.uv),macroUvDy=dfdy(in.uv);
    MacroRayHit macroHit = macroTraceGrains(in.wpos,normalize(in.nrm),in.uv,
        dfdx(in.wpos),dfdy(in.wpos),macroUvDx,macroUvDy,f.camPos.xyz,frontFacing,
        in.pos.z,f.viewProj,macroAppearance.metric,macroAppearance.keys,
        macroAppearance.grain,macroAppearance.shape,macroAppearance.view,f.sunDir.xyz,macroAppearance.pigment.z,tex3,s3,float2(m.pbr.z,fmod(m.misc.w,64.0f)>=32.0f?1.0f:0.0f));
    macroDepth = macroHit.depth;
    float macroChartFp=max(length(macroUvDx*macroAppearance.metric.xy),length(macroUvDy*macroAppearance.metric.xy));
    float macroStretch=macroHit.hit?max(1.0f,macroHit.localFootprint/max(macroChartFp,1e-20f)):1.0f;
    float2 macroMapDx=macroUvDx*macroStretch,macroMapDy=macroUvDy*macroStretch;
    float macroColorStretch=macroStretch;
    if((macroAppearance.keys.w&255u)==10u&&macroHit.grainHit)
        macroColorStretch=max(macroStretch,mix(1.0f,min(16384.0f,1.5f*macroAppearance.grain.z/max(macroChartFp,1e-12f)),macroHit.visibility));
    float2 macroColorDx=macroUvDx*macroColorStretch,macroColorDy=macroUvDy*macroColorStretch;
)MSL");
    // The ordinary chart field remains the miss/far fallback; a valid
    // granular hit evaluates its independent material-space pigment.
    if(!replaceAppearanceAnchor(g,
        "base.rgb = macroRefineAlbedo(base.rgb,macroHit.uv,dFdx(macroHit.uv),dFdy(macroHit.uv),macro_metric,macro_detail,macro_keys);",
        "base.rgb = macroGrainAlbedo(base.rgb,macroHit,macroMapDx,macroMapDy,macro_metric,macro_detail,macro_keys,macro_pigment);")||
       (buildMsl && !replaceAppearanceAnchor(m,
        "base.rgb = macroRefineAlbedo(base.rgb,macroHit.uv,dfdx(macroHit.uv),dfdy(macroHit.uv),macroAppearance.metric,macroAppearance.detail,macroAppearance.keys);",
        "base.rgb = macroGrainAlbedo(base.rgb,macroHit,macroMapDx,macroMapDy,macroAppearance.metric,macroAppearance.detail,macroAppearance.keys,macroAppearance.pigment);")))return false;
    // The thin-sheet subsurface permutation is injected before MACRO.
    // Its extra ORM/thickness lookup shares tex2/4 with the PBR lookups.
    // Rewrite that exact additional anchor first; then the ordinary
    // one-occurrence guards below remain strict. Both paths use the
    // same hit UV and original chart footprint.
    constexpr std::string_view sssG="vec4 sssT = m_sss4.y > 1.5 ? texture(tex2, macroHit.uv) : texture(tex4, macroHit.uv);";
    constexpr std::string_view sssM="float4 sssT = m.sss4.y > 1.5f ? tex2.sample(s2, macroHit.uv) : tex4.sample(s4, macroHit.uv);";
    const bool hasSssG=g.find("AiverseSss sss =")!=std::string::npos;
    const bool hasSssM=buildMsl&&m.find("AiverseSss sss =")!=std::string::npos;
    if(buildMsl&&hasSssG!=hasSssM)return false;
    if(hasSssG&&(
        !replaceAppearanceAnchor(g,sssG,"vec4 sssT = m_sss4.y > 1.5 ? textureGrad(tex2, macroHit.uv, macroMapDx, macroMapDy) : textureGrad(tex4, macroHit.uv, macroMapDx, macroMapDy);")||
        (buildMsl && !replaceAppearanceAnchor(m,sssM,"float4 sssT = m.sss4.y > 1.5f ? tex2.sample(s2, macroHit.uv, gradient2d(macroMapDx, macroMapDy)) : tex4.sample(s4, macroHit.uv, gradient2d(macroMapDx, macroMapDy));"))))return false;
    // Never use differences between adjacent grains as texture gradients.
    // Preserve the base chart derivatives, widened by the analytical hit
    // footprint, for every existing PBR material lookup. Atomic injection:
    // if the renderer changes an anchor, keep the original fallback route.
    if(!replaceAppearanceAnchor(g,"macroOpticsField(macroHit.uv,macroFacetUvDx,macroFacetUvDy,",
           "macroOpticsField(macroHit.uv,macroMapDx,macroMapDy,")||
       (buildMsl && !replaceAppearanceAnchor(m,"macroOpticsField(macroHit.uv,macroFacetUvDx,macroFacetUvDy,",
           "macroOpticsField(macroHit.uv,macroMapDx,macroMapDy,"))||
       !replaceAppearanceAnchor(g,"macroMicrofacetField(macroHit.uv,macroFacetUvDx,macroFacetUvDy,",
           "macroMicrofacetField(macroHit.uv,macroMapDx,macroMapDy,")||
       (buildMsl && !replaceAppearanceAnchor(m,"macroMicrofacetField(macroHit.uv,macroFacetUvDx,macroFacetUvDy,",
           "macroMicrofacetField(macroHit.uv,macroMapDx,macroMapDy,"))||
       !replaceAppearanceAnchor(g,"dFdx(macroHit.uv), dy = dFdy(macroHit.uv)","macroMapDx, dy = macroMapDy")||
       (buildMsl && !replaceAppearanceAnchor(m,"dfdx(macroHit.uv), dy = dfdy(macroHit.uv)","macroMapDx, dy = macroMapDy"))||
       !replaceAppearanceAnchor(g,"texture(tex1, opticalUv)","textureGrad(tex1, opticalUv, macroColorDx, macroColorDy)")||
       (buildMsl && !replaceAppearanceAnchor(m,"tex1.sample(s1, opticalUv)","tex1.sample(s1, opticalUv, gradient2d(macroColorDx,macroColorDy))"))||
       !replaceAppearanceAnchor(g,"texture(tex2, macroHit.uv)","textureGrad(tex2, macroHit.uv, macroMapDx, macroMapDy)")||
       (buildMsl && !replaceAppearanceAnchor(m,"tex2.sample(s2, macroHit.uv)","tex2.sample(s2, macroHit.uv, gradient2d(macroMapDx,macroMapDy))"))||
       !replaceAppearanceAnchor(g,"texture(tex5,macroHit.uv)","textureGrad(tex5,macroHit.uv,macroMapDx,macroMapDy)")||
       (buildMsl && !replaceAppearanceAnchor(m,"tex5.sample(s5,macroHit.uv)","tex5.sample(s5,macroHit.uv,gradient2d(macroMapDx,macroMapDy))"))||
       !replaceAppearanceAnchor(g,"texture(tex4, macroHit.uv)","textureGrad(tex4, macroHit.uv, macroMapDx, macroMapDy)")||
       (buildMsl && !replaceAppearanceAnchor(m,"tex4.sample(s4, macroHit.uv)","tex4.sample(s4, macroHit.uv, gradient2d(macroMapDx,macroMapDy))"))||
       !replaceAppearanceAnchor(g,"texture(tex6, macroHit.uv)","textureGrad(tex6, macroHit.uv, macroMapDx, macroMapDy)")||
       (buildMsl && !replaceAppearanceAnchor(m,"tex6.sample(s6, macroHit.uv)","tex6.sample(s6, macroHit.uv, gradient2d(macroMapDx,macroMapDy))")))return false;
    // The high-frequency hit positions are discontinuous across pixels.
    // Use the stable receiver plane for resolved granular and continuous
    // relief, including the substrate between grains. Keep the actual hit depth.
    if(!replaceAppearanceAnchor(g,"shadowCascadeAt(macroHit.position, shadowNormal, m_emissive.w, false, thin > 0.0)",
        "shadowCascadeAt(macroHit.position, shadowNormal, m_emissive.w, true, thin > 0.0)")||
       (buildMsl && !replaceAppearanceAnchor(m,"shadowCascadeAt(f, macroHit.position, shadowNormal, in.pos.xy, tex0, s0, m.emissive.w, tex24, false, thin > 0.0f)",
        "shadowCascadeAt(f, macroHit.position, shadowNormal, in.pos.xy, tex0, s0, m.emissive.w, tex24, true, thin > 0.0f)")))return false;
    // The original normal-map evaluation remains intact. Move it onto the
    // analytic normal only for front faces; base misses are identity.
    if(!replaceAppearanceAnchor(g,"    float metallic = PALETTE_PBR.x, rough = PALETTE_PBR.y, ao = 1.0;",
        "    if(macroHit.hit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,v_tan,macroHit.supportTangent),macroHit.normal);\n    if((macro_keys.w&255u)==10u && macroHit.grainHit) n=normalize(mix(n,macroHit.normal,macroHit.visibility));\n    float metallic = PALETTE_PBR.x, rough = PALETTE_PBR.y, ao = 1.0;")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float metallic = m.pbr.x, rough = m.pbr.y, ao = 1.0;",
        "    if(macroHit.hit) n=macroRotateNormal(n,macroSiteShadingNormal(shadowNormal,in.tan,macroHit.supportTangent),macroHit.normal);\n    if((macroAppearance.keys.w&255u)==10u && macroHit.grainHit) n=normalize(mix(n,macroHit.normal,macroHit.visibility));\n    float metallic = m.pbr.x, rough = m.pbr.y, ao = 1.0;"))||
       // Modulate direct-sun visibility after baked shadow selection.
       // Subtractive lightmaps already bake the direct light.
       !replaceAppearanceAnchor(g,"    vec3 diff = base.rgb * (1.0 - metallic);",
           "    if(giMode!=3 && macroHit.sunVisibility<1.0) sh *= macroHit.sunVisibility;\n    vec3 diff = base.rgb * (1.0 - metallic);")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float3 diff = base.rgb * (1.0 - metallic);",
           "    if(giMode!=3 && macroHit.sunVisibility<1.0f) sh *= macroHit.sunVisibility;\n    float3 diff = base.rgb * (1.0 - metallic);"))||
       (buildMsl && !analyticMslDepthOutput(m)))return false;
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}

inline bool injectAnalyticShaders(std::string& fs,std::string& msl) {
    return injectAnalyticShaders(fs,msl,true);
}
inline bool injectAnalyticGlsl(std::string& fs) {
    std::string unused;
    return injectAnalyticShaders(fs,unused,false);
}

} // namespace aiverse::render::macro
