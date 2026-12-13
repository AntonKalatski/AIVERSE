#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"
// Material detail on already rasterized LOD/STRATA surfaces. No extra mesh
// or point cloud; this first fused appearance path does not displace depth.
#include "MacroAppearanceShared.h"
#include "MacroSedimentReliefShaders.h"
#include <string>
#include <string_view>

namespace aiverse::render::macro {
AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kAppearanceGlsl,
    R"GLSL(
layout(std140) uniform U6 { vec4 macro_metric; vec4 macro_detail; uvec4 macro_keys; };
bool macroFinite2(vec2 v){return !any(isnan(v))&&!any(isinf(v));}
bool macroFinite3(vec3 v){return !any(isnan(v))&&!any(isinf(v));}
uint macroMix32(uint x) {
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u;
    x *= 0x846ca68bu; x ^= x >> 16u; return x;
}
float macroHash(uint seed, ivec2 cell, uint channel) {
    uint h = macroMix32(seed ^ macroMix32(uint(cell.x)) ^
             macroMix32(uint(cell.y) ^ 0xa942d51bu) ^ macroMix32(channel));
    return float(h >> 8u) * (2.0 / 16777215.0) - 1.0;
}
float macroNoise(uint seed, ivec2 cell, vec2 f, uint ch) {
    return mix(mix(macroHash(seed,cell,ch),macroHash(seed,cell+ivec2(1,0),ch),f.x),
               mix(macroHash(seed,cell+ivec2(0,1),ch),macroHash(seed,cell+ivec2(1,1),ch),f.x),f.y);
}
float macroSedimentBand(ivec2 cell,vec2 f,uint seed,uint band,float ratio,float field,float pocket,bool dark){
    if(band<2u)return 0.18*field;
    vec2 d=f-0.5-0.29*vec2(macroHash(seed,cell,6u),macroHash(seed,cell,7u));
    float radius=0.035+0.076*(1.0+macroHash(seed,cell,8u));
    float slope=0.55*macroHash(seed,cell,9u);
    vec2 axis=abs(vec2(d.x+slope*d.y,(d.y-0.38*slope*d.x)*1.45));
    float distance=max(axis.x,axis.y)+0.28*min(axis.x,axis.y);
    float edge=max(0.022,ratio*0.75);
    float fleck=1.0-smoothstep(radius-edge,radius+edge,distance);
    float filtered=1.0-smoothstep(0.08,0.33,ratio);
    float occupied=macroHash(seed,cell,10u)<pocket?1.0:0.0;
    float pigment=(dark?-0.90:0.33)*(fleck-0.045)*occupied*filtered*(1.3+0.7*field);
    return 0.23*field+pigment*2.8;
}
vec3 macroRefineAlbedo(vec3 base, vec2 uv, vec2 du, vec2 dv,
                       vec4 metric, vec4 detail, uvec4 keys) {
    if (!macroFinite3(base) || !macroFinite2(uv) ||
        !macroFinite2(du) || !macroFinite2(dv) ||
        min(base.x,min(base.y,base.z)) < 0.0 ||
        max(base.x,max(base.y,base.z)) > 1.0 ||
        detail.x <= 0.0 || detail.w <= 0.0 || keys.y == 0u || (keys.z&255u) == 0u) return base;
    vec2 p = uv * metric.xy;
    // Derivatives of the unwrapped material coordinates, not gl_FragCoord.
    // A conservative precision floor prevents fake sub-ULP detail at large
    // chart coordinates. Deep grain-local coordinates are a later point path.
    float footprint = max(length(du * metric.xy),length(dv * metric.xy));
    footprint = max(footprint,max(abs(p.x),abs(p.y)) * 0.0000002384185791015625);
    uint bands=keys.y&255u,pattern=(keys.y>>8u)&255u;
    if(pattern==1u)p.x*=0.125;
    else if(pattern==2u)p.y*=0.125;
    else if(pattern==3u)p.x*=0.03125;
    else if(pattern==4u)p.y*=0.03125;
    bool sediment=pattern==5u||pattern==6u;
    // Resolved grains carry their own pigment. Only one fine chart band is
    // needed while the footprint is far smaller than a sediment deposit.
    float meso=sediment?smoothstep(0.00055,0.0025,footprint/metric.z):1.0;
    float fine=0.0;
    if(meso<1.0){
        float lastBand=metric.z*exp2(1.0-float(bands));
        float fineScale=min(metric.z,max(lastBand,metric.w*32.0));
        vec2 q=p/fineScale;
        if(fineScale<metric.z*0.125&&footprint<0.5*fineScale&&max(abs(q.x),abs(q.y))<1048576.0){
            vec2 t=q-floor(q);t=t*t*(3.0-2.0*t);
            fine=0.16*detail.x*(1.0-smoothstep(0.125,0.5,footprint/fineScale))*
                macroNoise(keys.x^0x23ccb491u,ivec2(floor(q)),t,0u);
        }
        if(meso==0.0)return base+min(base,vec3(1.0)-base)*fine;
    }
    float pocket=0.0;
    if(sediment){
        vec2 q=p/metric.z;
        if(max(abs(q.x),abs(q.y))<1048576.0){
            vec2 f=q-floor(q);f=f*f*(3.0-2.0*f);
            pocket=clamp(0.05+1.5*macroNoise(keys.x^0xe828a99bu,ivec2(floor(q)),f,0u),-0.9,0.95);
        }
    }
    float scale = metric.z, amplitude = 1.0;
    vec3 sum = vec3(0.0);
    for (uint i = 0u; i < 24u; ++i) {
        if (i >= bands || scale < metric.w || amplitude <= 0.0) break;
        float ratio = footprint / scale;
        if (ratio >= 0.5) break;
        vec2 lattice = p / scale;
        if(sediment){
            vec2 axis=(i&1u)!=0u?vec2(0.28,-0.96):vec2(0.8,0.6);
            lattice=vec2(dot(axis,lattice),dot(vec2(-axis.y,axis.x),lattice));
        }
        if (!macroFinite2(lattice) || max(abs(lattice.x),abs(lattice.y)) >= 1048576.0) break;
        vec2 floorCell = floor(lattice);
        ivec2 cell = ivec2(floorCell);
        vec2 t = lattice - floorCell;
        t = t*t*(3.0-2.0*t);
        float weight = amplitude * (1.0-smoothstep(0.125,0.5,ratio));
        uint bandSeed = macroMix32(keys.x ^ macroMix32(i));
        float mono = macroNoise(bandSeed,cell,t,0u);
        if(pattern==5u||pattern==6u)mono=macroSedimentBand(cell,lattice-floorCell,bandSeed,i,ratio,mono,pocket,pattern==6u);
        vec3 n = vec3(mono);
        if (detail.y > 0.0)
            n = mix(n,vec3(macroNoise(bandSeed,cell,t,1u),
                           macroNoise(bandSeed,cell,t,2u),
                           macroNoise(bandSeed,cell,t,3u)),detail.y);
        sum += weight * n;
        amplitude *= detail.z; scale *= 0.5;
    }
    vec3 delta = clamp(sum * (detail.x / detail.w),vec3(-1.0),vec3(1.0));
    if(meso<1.0)delta=mix(vec3(fine),delta,meso);
    return base + min(base,vec3(1.0)-base)*delta;
}

// Single effective surface coating. Physical thickness changes hiding
// power, not geometry; unresolved patch detail keeps nominal coverage.
float macroCoatingWeight(vec2 uv,vec2 du,vec2 dv,vec4 metric,uvec4 keys){
    uint kind=keys.z>>24u,cov=(keys.w>>8u)&255u,thickness=(keys.w>>16u)&255u;
    if((keys.z&255u)==0u||kind==0u||kind>4u||cov==0u||thickness==0u)return 0.0;
    float mean=float(cov)/255.0,t=float(thickness)/255.0;
    float scale=exp2(-16.0+16.0*float(keys.w>>24u)/255.0);
    float coverage=mean;
    if(mean<1.0&&macroFinite2(uv)&&macroFinite2(du)&&macroFinite2(dv)){
        vec2 p=uv*metric.xy;
        float fp=max(max(length(du*metric.xy),length(dv*metric.xy)),
            max(abs(p.x),abs(p.y))*0.0000002384185791015625);
        float fade=1.0-smoothstep(0.125,0.5,fp/scale);
        vec2 lattice=p/scale;
        if(fade>0.0&&macroFinite2(lattice)&&max(abs(lattice.x),abs(lattice.y))<1048576.0){
            vec2 cell=floor(lattice),frac=lattice-cell;
            frac=frac*frac*(3.0-2.0*frac);
            float n=macroNoise(macroMix32(keys.x^0x636f6174u),ivec2(cell),frac,0u);
            coverage=clamp(mean+min(mean,1.0-mean)*n*fade,0.0,1.0);
        }
    }
    float extinction=kind==1u?20000.0:kind==2u?3000.0:kind==3u?1800.0:900.0;
    return coverage*(1.0-exp(-0.05*t*t*extinction));
}
void macroApplyCoating(inout vec3 base,inout float rough,inout float metallic,uint kind,float w){
    if(!(w>0.0))return;
    if(kind==1u){
        base*=(1.0-0.35*w*(1.0-clamp(metallic,0.0,1.0)));
        rough=mix(rough,0.12,w);
        return;
    }
    vec3 tint;
    float target;
    if(kind==2u){tint=vec3(0.48,0.40,0.30);target=0.88;}
    else if(kind==3u){tint=vec3(0.32,0.11,0.045);target=0.83;}
    else if(kind==4u){tint=vec3(0.86,0.90,0.94);target=0.75;}
    else return;
    base=mix(base,tint,w);rough=mix(rough,target,w);metallic=mix(metallic,0.0,w);
}

// Resolved dielectric micro-optics; no background sampling or extra light.
vec3 macroOpticsField(vec2 uv,vec2 du,vec2 dv,vec4 metric,uvec4 keys){
    uint iorCode=(keys.z>>8u)&255u,coupling=(keys.z>>16u)&255u;
    vec3 field=vec3(1.5,0.0,0.0);
    if((iorCode|coupling)==0u||(keys.z&255u)==0u||!macroFinite2(uv)||
       !macroFinite2(du)||!macroFinite2(dv)||!(metric.z>0.0))return field;
    vec2 p=uv*metric.xy;
    float fp=max(max(length(du*metric.xy),length(dv*metric.xy)),
        max(abs(p.x),abs(p.y))*0.0000002384185791015625);
    float ratio=fp/metric.z;
    if(!(!isnan(ratio)&&!isinf(ratio))||ratio>=0.5)return field;
    float fade=1.0-smoothstep(0.125,0.5,ratio);
    if(iorCode!=0u){field.x=1.0+float(iorCode-1u)*(1.5/254.0);field.y=fade;}
    field.z=float(coupling)*(1.0/255.0)*fade;
    return field;
}
float macroDielectricF0(float ior){
    float r=(ior-1.0)/(ior+1.0);
    return r*r;
}
float macroDielectricFresnel(float ior,float cosine){
    if(ior==1.0)return 0.0;
    float ci=clamp(cosine,0.0,1.0);
    if(ci<=0.0)return 1.0;
    float ct=sqrt(max(0.0,1.0-(1.0-ci*ci)/(ior*ior)));
    float rs=(ci-ior*ct)/(ci+ior*ct),rp=(ior*ci-ct)/(ior*ci+ct);
    return clamp(0.5*(rs*rs+rp*rp),0.0,1.0);
}
float macroOpticsF0(vec3 optics){
    if(!(optics.y>0.0))return 0.04;
    return mix(0.04,macroDielectricF0(optics.x),optics.y);
}
vec3 macroOpticsFresnel(vec3 original,vec3 optics,float cosine,float metallic){
    float weight=optics.y*(1.0-metallic);
    if(!(weight>0.0))return original;
    float c=clamp(cosine,0.0,1.0),f0=macroDielectricF0(optics.x);
    float schlick=f0+(1.0-f0)*pow(1.0-c,5.0);
    return clamp(original+vec3(weight*(macroDielectricFresnel(optics.x,c)-schlick)),vec3(0.0),vec3(1.0));
}
float macroOpticsDiffuse(vec3 optics,float ndl,float ndv){
    if(!(optics.z>0.0))return 1.0;
    float ior=mix(1.5,optics.x,optics.y);
    float transmission=(1.0-macroDielectricFresnel(ior,ndl))*(1.0-macroDielectricFresnel(ior,ndv));
    return mix(1.0,transmission,optics.z);
}

 // Optical detail is independent of albedo. Both optical bytes are zero for
 // every old material; a uniform early-out skips the noise in that case.
vec2 macroMicrofacetField(vec2 uv,vec2 du,vec2 dv,vec4 metric,uvec4 keys){
    uint strength=(keys.y>>16u)&255u,aniso=(keys.y>>24u)&255u;
    if((strength|aniso)==0u||(keys.z&255u)==0u||!macroFinite2(uv)||!macroFinite2(du)||
       !macroFinite2(dv)||!(metric.z>0.0))return vec2(0.0);
    vec2 p=uv*metric.xy;
    float fp=max(max(length(du*metric.xy),length(dv*metric.xy)),
        max(abs(p.x),abs(p.y))*0.0000002384185791015625);
    float ratio=fp/metric.z;
    if(!(!isnan(ratio)&&!isinf(ratio))||ratio>=0.5)return vec2(0.0);
    uint pattern=(keys.y>>8u)&255u;
    if(pattern==1u)p.x*=0.125;
    else if(pattern==2u)p.y*=0.125;
    else if(pattern==3u)p.x*=0.03125;
    else if(pattern==4u)p.y*=0.03125;
    vec2 lattice=p/metric.z;
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0)return vec2(0.0);
    float fade=1.0-smoothstep(0.125,0.5,ratio);
    float anisoWeight=float(aniso)*(1.0/255.0)*fade;
    if(strength==0u)return vec2(0.0,anisoWeight);
    vec2 floorCell=floor(lattice),t=lattice-floorCell;
    t=t*t*(3.0-2.0*t);
    float n=macroNoise(macroMix32(keys.x^0x6d666163u),ivec2(floorCell),t,0u);
    return vec2(float(strength)*(1.0/255.0)*fade*n,anisoWeight);
}
float macroRefineRoughness(float rough,float delta){
    if(delta==0.0)return rough;
    float headroom=min(rough-0.045,1.0-rough);
    return clamp(rough+headroom*clamp(delta,-1.0,1.0),0.045,1.0);
}
// Reconstruct the axis of the TRANSFORMED chart from source derivatives.
// Project onto the final normal, including normal maps and analytic hits.
// Axis sign is immaterial for the squared anisotropic GGX terms.
float macroMicrofacetDirect(float legacyD,float legacyVis,float rough,float strength,
        vec3 n,vec3 H,vec3 L,vec3 V,vec3 dpdx,vec3 dpdy,
        vec2 dudx,vec2 dudy,uvec4 keys){
    float legacy=legacyD*legacyVis;
    if(!(strength>0.0)||!macroFinite3(n)||!macroFinite3(H)||!macroFinite3(L)||
       !macroFinite3(V)||!macroFinite3(dpdx)||!macroFinite3(dpdy)||
       !macroFinite2(dudx)||!macroFinite2(dudy))return legacy;
    float jac=dudx.x*dudy.y-dudx.y*dudy.x;
    float scale=max(length(dudx)*length(dudy),1e-30);
    if(!(!isnan(jac)&&!isinf(jac))||abs(jac)<=scale*1e-4)return legacy;
    uint pattern=(keys.y>>8u)&255u;
    vec3 tangent=(pattern==2u||pattern==4u)?
        (dpdy*dudx.x-dpdx*dudy.x)/jac:(dpdx*dudy.y-dpdy*dudx.y)/jac;
    if(!macroFinite3(tangent))return legacy;
    tangent-=n*dot(n,tangent);
    float len2=dot(tangent,tangent);
    if(!(!isnan(len2)&&!isinf(len2))||len2<=1e-12)return legacy;
    vec3 T=tangent/sqrt(len2),B=cross(n,T);
    vec3 h=vec3(dot(H,T),dot(H,B),dot(H,n));
    vec3 l=vec3(dot(L,T),dot(L,B),dot(L,n));
    vec3 v=vec3(dot(V,T),dot(V,B),dot(V,n));
    if(!(h.z>0.0&&l.z>0.0&&v.z>0.0))return legacy;
    float a=rough*rough,aspect=sqrt(max(0.1,1.0-0.9*strength));
    float au=max(0.045*0.045,a*aspect),av=min(1.0,a/aspect);
    vec3 scaledH=vec3(h.x/au,h.y/av,h.z);
    float d=dot(scaledH,scaledH);
    float D=1.0/(3.14159265*au*av*d*d);
    float vis=0.5/max(l.z*length(vec3(v.xy*vec2(au,av),v.z))+
        v.z*length(vec3(l.xy*vec2(au,av),l.z)),1e-7);
    // Smooth identity to the engine's original Schlick masking at zero.
    float result=D*mix(legacyVis,vis,strength);
    return (!isnan(result)&&!isinf(result))&&result>=0.0?result:legacy;
}
)GLSL");
// WebGL has no Metal backend; keep the source interface without its payload.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kAppearanceMsl="";
#else
inline constexpr const char* kAppearanceMsl=R"MSL(
struct MacroAppearanceU { float4 metric,detail; uint4 keys; };
bool macroFinite2(float2 v){return all(isfinite(v));}
bool macroFinite3(float3 v){return all(isfinite(v));}
uint macroMix32(uint x) {
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u;
    x *= 0x846ca68bu; x ^= x >> 16u; return x;
}
float macroHash(uint seed, int2 cell, uint channel) {
    uint h = macroMix32(seed ^ macroMix32(uint(cell.x)) ^
             macroMix32(uint(cell.y) ^ 0xa942d51bu) ^ macroMix32(channel));
    return float(h >> 8u) * (2.0f / 16777215.0f) - 1.0f;
}
float macroNoise(uint seed, int2 cell, float2 f, uint ch) {
    return mix(mix(macroHash(seed,cell,ch),macroHash(seed,cell+int2(1,0),ch),f.x),
               mix(macroHash(seed,cell+int2(0,1),ch),macroHash(seed,cell+int2(1,1),ch),f.x),f.y);
}
float macroSedimentBand(int2 cell,float2 f,uint seed,uint band,float ratio,float field,float pocket,bool dark){
    if(band<2u)return 0.18f*field;
    float2 d=f-0.5f-0.29f*float2(macroHash(seed,cell,6u),macroHash(seed,cell,7u));
    float radius=0.035f+0.076f*(1.0f+macroHash(seed,cell,8u));
    float slope=0.55f*macroHash(seed,cell,9u);
    float2 axis=abs(float2(d.x+slope*d.y,(d.y-0.38f*slope*d.x)*1.45f));
    float distance=max(axis.x,axis.y)+0.28f*min(axis.x,axis.y);
    float edge=max(0.022f,ratio*0.75f);
    float fleck=1.0f-smoothstep(radius-edge,radius+edge,distance);
    float filtered=1.0f-smoothstep(0.08f,0.33f,ratio);
    float occupied=macroHash(seed,cell,10u)<pocket?1.0f:0.0f;
    float pigment=(dark?-0.90f:0.33f)*(fleck-0.045f)*occupied*filtered*(1.3f+0.7f*field);
    return 0.23f*field+pigment*2.8f;
}
float3 macroRefineAlbedo(float3 base, float2 uv, float2 du, float2 dv,
                       float4 metric, float4 detail, uint4 keys) {
    if (!macroFinite3(base) || !macroFinite2(uv) ||
        !macroFinite2(du) || !macroFinite2(dv) ||
        min(base.x,min(base.y,base.z)) < 0.0f ||
        max(base.x,max(base.y,base.z)) > 1.0f ||
        detail.x <= 0.0f || detail.w <= 0.0f || keys.y == 0u || (keys.z&255u) == 0u) return base;
    float2 p = uv * metric.xy;
    // Derivatives of the unwrapped material coordinates, not gl_FragCoord.
    // A conservative precision floor prevents fake sub-ULP detail at large
    // chart coordinates. Deep grain-local coordinates are a later point path.
    float footprint = max(length(du * metric.xy),length(dv * metric.xy));
    footprint = max(footprint,max(abs(p.x),abs(p.y)) * 0.0000002384185791015625f);
    uint bands=keys.y&255u,pattern=(keys.y>>8u)&255u;
    if(pattern==1u)p.x*=0.125f;
    else if(pattern==2u)p.y*=0.125f;
    else if(pattern==3u)p.x*=0.03125f;
    else if(pattern==4u)p.y*=0.03125f;
    bool sediment=pattern==5u||pattern==6u;
    // Resolved grains carry their own pigment. Only one fine chart band is
    // needed while the footprint is far smaller than a sediment deposit.
    float meso=sediment?smoothstep(0.00055f,0.0025f,footprint/metric.z):1.0f;
    float fine=0.0f;
    if(meso<1.0f){
        float lastBand=metric.z*exp2(1.0f-float(bands));
        float fineScale=min(metric.z,max(lastBand,metric.w*32.0f));
        float2 q=p/fineScale;
        if(fineScale<metric.z*0.125f&&footprint<0.5f*fineScale&&max(abs(q.x),abs(q.y))<1048576.0f){
            float2 t=q-floor(q);t=t*t*(3.0f-2.0f*t);
            fine=0.16f*detail.x*(1.0f-smoothstep(0.125f,0.5f,footprint/fineScale))*
                macroNoise(keys.x^0x23ccb491u,int2(floor(q)),t,0u);
        }
        if(meso==0.0f)return base+min(base,float3(1.0f)-base)*fine;
    }
    float pocket=0.0f;
    if(sediment){
        float2 q=p/metric.z;
        if(max(abs(q.x),abs(q.y))<1048576.0f){
            float2 f=q-floor(q);f=f*f*(3.0f-2.0f*f);
            pocket=clamp(0.05f+1.5f*macroNoise(keys.x^0xe828a99bu,int2(floor(q)),f,0u),-0.9f,0.95f);
        }
    }
    float scale = metric.z, amplitude = 1.0f;
    float3 sum = float3(0.0f);
    for (uint i = 0u; i < 24u; ++i) {
        if (i >= bands || scale < metric.w || amplitude <= 0.0f) break;
        float ratio = footprint / scale;
        if (ratio >= 0.5f) break;
        float2 lattice = p / scale;
        if(sediment){
            float2 axis=(i&1u)!=0u?float2(0.28f,-0.96f):float2(0.8f,0.6f);
            lattice=float2(dot(axis,lattice),dot(float2(-axis.y,axis.x),lattice));
        }
        if (!macroFinite2(lattice) || max(abs(lattice.x),abs(lattice.y)) >= 1048576.0f) break;
        float2 floorCell = floor(lattice);
        int2 cell = int2(floorCell);
        float2 t = lattice - floorCell;
        t = t*t*(3.0f-2.0f*t);
        float weight = amplitude * (1.0f-smoothstep(0.125f,0.5f,ratio));
        uint bandSeed = macroMix32(keys.x ^ macroMix32(i));
        float mono = macroNoise(bandSeed,cell,t,0u);
        if(pattern==5u||pattern==6u)mono=macroSedimentBand(cell,lattice-floorCell,bandSeed,i,ratio,mono,pocket,pattern==6u);
        float3 n = float3(mono);
        if (detail.y > 0.0f)
            n = mix(n,float3(macroNoise(bandSeed,cell,t,1u),
                           macroNoise(bandSeed,cell,t,2u),
                           macroNoise(bandSeed,cell,t,3u)),detail.y);
        sum += weight * n;
        amplitude *= detail.z; scale *= 0.5f;
    }
    float3 delta = clamp(sum * (detail.x / detail.w),float3(-1.0f),float3(1.0f));
    if(meso<1.0f)delta=mix(float3(fine),delta,meso);
    return base + min(base,float3(1.0f)-base)*delta;
}

// Single effective surface coating. Physical thickness changes hiding
// power, not geometry; unresolved patch detail keeps nominal coverage.
float macroCoatingWeight(float2 uv,float2 du,float2 dv,float4 metric,uint4 keys){
    uint kind=keys.z>>24u,cov=(keys.w>>8u)&255u,thickness=(keys.w>>16u)&255u;
    if((keys.z&255u)==0u||kind==0u||kind>4u||cov==0u||thickness==0u)return 0.0f;
    float mean=float(cov)/255.0f,t=float(thickness)/255.0f;
    float scale=exp2(-16.0f+16.0f*float(keys.w>>24u)/255.0f);
    float coverage=mean;
    if(mean<1.0f&&macroFinite2(uv)&&macroFinite2(du)&&macroFinite2(dv)){
        float2 p=uv*metric.xy;
        float fp=max(max(length(du*metric.xy),length(dv*metric.xy)),
            max(abs(p.x),abs(p.y))*0.0000002384185791015625f);
        float fade=1.0f-smoothstep(0.125f,0.5f,fp/scale);
        float2 lattice=p/scale;
        if(fade>0.0f&&macroFinite2(lattice)&&max(abs(lattice.x),abs(lattice.y))<1048576.0f){
            float2 cell=floor(lattice),frac=lattice-cell;
            frac=frac*frac*(3.0f-2.0f*frac);
            float n=macroNoise(macroMix32(keys.x^0x636f6174u),int2(cell),frac,0u);
            coverage=clamp(mean+min(mean,1.0f-mean)*n*fade,0.0f,1.0f);
        }
    }
    float extinction=kind==1u?20000.0f:kind==2u?3000.0f:kind==3u?1800.0f:900.0f;
    return coverage*(1.0f-exp(-0.05f*t*t*extinction));
}
void macroApplyCoating(thread float3& base,thread float& rough,thread float& metallic,uint kind,float w){
    if(!(w>0.0f))return;
    if(kind==1u){
        base*=(1.0f-0.35f*w*(1.0f-clamp(metallic,0.0f,1.0f)));
        rough=mix(rough,0.12f,w);
        return;
    }
    float3 tint;
    float target;
    if(kind==2u){tint=float3(0.48f,0.40f,0.30f);target=0.88f;}
    else if(kind==3u){tint=float3(0.32f,0.11f,0.045f);target=0.83f;}
    else if(kind==4u){tint=float3(0.86f,0.90f,0.94f);target=0.75f;}
    else return;
    base=mix(base,tint,w);rough=mix(rough,target,w);metallic=mix(metallic,0.0f,w);
}

// Resolved dielectric micro-optics; no background sampling or extra light.
float3 macroOpticsField(float2 uv,float2 du,float2 dv,float4 metric,uint4 keys){
    uint iorCode=(keys.z>>8u)&255u,coupling=(keys.z>>16u)&255u;
    float3 field=float3(1.5f,0.0f,0.0f);
    if((iorCode|coupling)==0u||(keys.z&255u)==0u||!macroFinite2(uv)||
       !macroFinite2(du)||!macroFinite2(dv)||!(metric.z>0.0f))return field;
    float2 p=uv*metric.xy;
    float fp=max(max(length(du*metric.xy),length(dv*metric.xy)),
        max(abs(p.x),abs(p.y))*0.0000002384185791015625f);
    float ratio=fp/metric.z;
    if(!isfinite(ratio)||ratio>=0.5f)return field;
    float fade=1.0f-smoothstep(0.125f,0.5f,ratio);
    if(iorCode!=0u){field.x=1.0f+float(iorCode-1u)*(1.5f/254.0f);field.y=fade;}
    field.z=float(coupling)*(1.0f/255.0f)*fade;
    return field;
}
float macroDielectricF0(float ior){
    float r=(ior-1.0f)/(ior+1.0f);
    return r*r;
}
float macroDielectricFresnel(float ior,float cosine){
    if(ior==1.0f)return 0.0f;
    float ci=clamp(cosine,0.0f,1.0f);
    if(ci<=0.0f)return 1.0f;
    float ct=sqrt(max(0.0f,1.0f-(1.0f-ci*ci)/(ior*ior)));
    float rs=(ci-ior*ct)/(ci+ior*ct),rp=(ior*ci-ct)/(ior*ci+ct);
    return clamp(0.5f*(rs*rs+rp*rp),0.0f,1.0f);
}
float macroOpticsF0(float3 optics){
    if(!(optics.y>0.0f))return 0.04f;
    return mix(0.04f,macroDielectricF0(optics.x),optics.y);
}
float3 macroOpticsFresnel(float3 original,float3 optics,float cosine,float metallic){
    float weight=optics.y*(1.0f-metallic);
    if(!(weight>0.0f))return original;
    float c=clamp(cosine,0.0f,1.0f),f0=macroDielectricF0(optics.x);
    float schlick=f0+(1.0f-f0)*pow(1.0f-c,5.0f);
    return clamp(original+float3(weight*(macroDielectricFresnel(optics.x,c)-schlick)),float3(0.0f),float3(1.0f));
}
float macroOpticsDiffuse(float3 optics,float ndl,float ndv){
    if(!(optics.z>0.0f))return 1.0f;
    float ior=mix(1.5f,optics.x,optics.y);
    float transmission=(1.0f-macroDielectricFresnel(ior,ndl))*(1.0f-macroDielectricFresnel(ior,ndv));
    return mix(1.0f,transmission,optics.z);
}

 // Optical detail is independent of albedo. Both optical bytes are zero for
 // every old material; a uniform early-out skips the noise in that case.
float2 macroMicrofacetField(float2 uv,float2 du,float2 dv,float4 metric,uint4 keys){
    uint strength=(keys.y>>16u)&255u,aniso=(keys.y>>24u)&255u;
    if((strength|aniso)==0u||(keys.z&255u)==0u||!macroFinite2(uv)||!macroFinite2(du)||
       !macroFinite2(dv)||!(metric.z>0.0f))return float2(0.0f);
    float2 p=uv*metric.xy;
    float fp=max(max(length(du*metric.xy),length(dv*metric.xy)),
        max(abs(p.x),abs(p.y))*0.0000002384185791015625f);
    float ratio=fp/metric.z;
    if(!isfinite(ratio)||ratio>=0.5f)return float2(0.0f);
    uint pattern=(keys.y>>8u)&255u;
    if(pattern==1u)p.x*=0.125f;
    else if(pattern==2u)p.y*=0.125f;
    else if(pattern==3u)p.x*=0.03125f;
    else if(pattern==4u)p.y*=0.03125f;
    float2 lattice=p/metric.z;
    if(!macroFinite2(lattice)||max(abs(lattice.x),abs(lattice.y))>=1048576.0f)return float2(0.0f);
    float fade=1.0f-smoothstep(0.125f,0.5f,ratio);
    float anisoWeight=float(aniso)*(1.0f/255.0f)*fade;
    if(strength==0u)return float2(0.0f,anisoWeight);
    float2 floorCell=floor(lattice),t=lattice-floorCell;
    t=t*t*(3.0f-2.0f*t);
    float n=macroNoise(macroMix32(keys.x^0x6d666163u),int2(floorCell),t,0u);
    return float2(float(strength)*(1.0f/255.0f)*fade*n,anisoWeight);
}
float macroRefineRoughness(float rough,float delta){
    if(delta==0.0f)return rough;
    float headroom=min(rough-0.045f,1.0f-rough);
    return clamp(rough+headroom*clamp(delta,-1.0f,1.0f),0.045f,1.0f);
}
// Reconstruct the axis of the TRANSFORMED chart from source derivatives.
// Project onto the final normal, including normal maps and analytic hits.
// Axis sign is immaterial for the squared anisotropic GGX terms.
float macroMicrofacetDirect(float legacyD,float legacyVis,float rough,float strength,
        float3 n,float3 H,float3 L,float3 V,float3 dpdx,float3 dpdy,
        float2 dudx,float2 dudy,uint4 keys){
    float legacy=legacyD*legacyVis;
    if(!(strength>0.0f)||!macroFinite3(n)||!macroFinite3(H)||!macroFinite3(L)||
       !macroFinite3(V)||!macroFinite3(dpdx)||!macroFinite3(dpdy)||
       !macroFinite2(dudx)||!macroFinite2(dudy))return legacy;
    float jac=dudx.x*dudy.y-dudx.y*dudy.x;
    float scale=max(length(dudx)*length(dudy),1e-30f);
    if(!isfinite(jac)||abs(jac)<=scale*1e-4f)return legacy;
    uint pattern=(keys.y>>8u)&255u;
    float3 tangent=(pattern==2u||pattern==4u)?
        (dpdy*dudx.x-dpdx*dudy.x)/jac:(dpdx*dudy.y-dpdy*dudx.y)/jac;
    if(!macroFinite3(tangent))return legacy;
    tangent-=n*dot(n,tangent);
    float len2=dot(tangent,tangent);
    if(!isfinite(len2)||len2<=1e-12f)return legacy;
    float3 T=tangent/sqrt(len2),B=cross(n,T);
    float3 h=float3(dot(H,T),dot(H,B),dot(H,n));
    float3 l=float3(dot(L,T),dot(L,B),dot(L,n));
    float3 v=float3(dot(V,T),dot(V,B),dot(V,n));
    if(!(h.z>0.0f&&l.z>0.0f&&v.z>0.0f))return legacy;
    float a=rough*rough,aspect=sqrt(max(0.1f,1.0f-0.9f*strength));
    float au=max(0.045f*0.045f,a*aspect),av=min(1.0f,a/aspect);
    float3 scaledH=float3(h.x/au,h.y/av,h.z);
    float d=dot(scaledH,scaledH);
    float D=1.0f/(3.14159265f*au*av*d*d);
    float vis=0.5f/max(l.z*length(float3(v.xy*float2(au,av),v.z))+
        v.z*length(float3(l.xy*float2(au,av),l.z)),1e-7f);
    // Smooth identity to the engine's original Schlick masking at zero.
    float result=D*mix(legacyVis,vis,strength);
    return isfinite(result)&&result>=0.0f?result:legacy;
}
)MSL";
#endif

inline bool replaceAppearanceAnchor(std::string& text,std::string_view anchor,
                                    const std::string& replacement) {
    const auto at=text.find(anchor);
    if(at==std::string::npos||text.find(anchor,at+anchor.size())!=std::string::npos)return false;
    text.replace(at,anchor.size(),replacement);return true;
}

// All-or-nothing injection. Called only on the ordinary, opaque model
// fragment permutation without another U6 consumer. The base shader
// source remains byte-for-byte unchanged on failure or opt-out.
inline bool injectAppearanceShaders(std::string& fs,std::string& msl,bool buildMsl) {
#if defined(__EMSCRIPTEN__)
    if(buildMsl)return false; // Unsupported backend; do not mutate sources.
#endif
    if(fs.find("macroRefineAlbedo")!=std::string::npos||
       (buildMsl && msl.find("macroRefineAlbedo")!=std::string::npos))return false;
    std::string g=fs,m;
    if(buildMsl)m=msl;
    if(!replaceAppearanceAnchor(g,"void main() {",std::string(kAppearanceGlsl)+"\nvoid main() {")||
       !replaceAppearanceAnchor(g,"    // SG_COLOR\n",
           "    // SG_COLOR\n    base.rgb = macroRefineAlbedo(base.rgb,v_uv,dFdx(v_uv),dFdy(v_uv),macro_metric,macro_detail,macro_keys);\n")||
       (buildMsl && !replaceAppearanceAnchor(m,"fragment float4 fs_main(",
           std::string(kAppearanceMsl)+"\nfragment float4 fs_main("))||
       (buildMsl && !replaceAppearanceAnchor(m,"constant LightU& lu [[buffer(6)]],",
           "constant LightU& lu [[buffer(6)]],\n                        constant MacroAppearanceU& macroAppearance [[buffer(7)]],"))||
       (buildMsl && !replaceAppearanceAnchor(m,"    // SG_COLOR\n",
           "    // SG_COLOR\n    base.rgb = macroRefineAlbedo(base.rgb,in.uv,dfdx(in.uv),dfdy(in.uv),macroAppearance.metric,macroAppearance.detail,macroAppearance.keys);\n")))
        return false;
    // Source derivatives precede analytic ray substitution. Optical fields
    // are injected atomically alongside the existing appearance shader.
    if(!replaceAppearanceAnchor(g,"    vec2 opticalUv = v_uv;",
           "    vec2 macroFacetUvDx=dFdx(v_uv),macroFacetUvDy=dFdy(v_uv);\n    vec3 macroFacetPosDx=dFdx(v_wpos),macroFacetPosDy=dFdy(v_wpos);\n    vec2 macroCoatingUv=v_uv;\n    vec2 opticalUv = v_uv;")||
       !replaceAppearanceAnchor(g,"    rough = clamp(rough, 0.045, 1.0);",
           "    rough = clamp(rough, 0.045, 1.0);\n    vec2 macroFacet=macroMicrofacetField(v_uv,macroFacetUvDx,macroFacetUvDy,macro_metric,macro_keys);\n    rough=macroRefineRoughness(rough,macroFacet.x);\n    vec3 macroOptics=macroOpticsField(v_uv,macroFacetUvDx,macroFacetUvDy,macro_metric,macro_keys);\n    float macroCoating=macroCoatingWeight(macroCoatingUv,macroFacetUvDx,macroFacetUvDy,macro_metric,macro_keys);\n    if(macroCoating>0.0){\n        vec3 layerBase=base.rgb;\n        macroApplyCoating(layerBase,rough,metallic,macro_keys.z>>24u,macroCoating);\n        base.rgb=layerBase;macroFacet.y*=1.0-macroCoating;macroOptics.yz*=1.0-macroCoating;\n    }")||
       !replaceAppearanceAnchor(g,"    vec3 spec = D * vis * F * ndl * 3.14159265;",
           "    vec3 spec = D * vis * F * ndl * 3.14159265;\n    if(macroFacet.y>0.0)\n        spec=macroMicrofacetDirect(D,vis,rough,macroFacet.y,n,H,L,V,\n            macroFacetPosDx,macroFacetPosDy,macroFacetUvDx,macroFacetUvDy,macro_keys)*F*ndl*3.14159265;")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float2 opticalUv = in.uv;",
           "    float2 macroFacetUvDx=dfdx(in.uv),macroFacetUvDy=dfdy(in.uv);\n    float3 macroFacetPosDx=dfdx(in.wpos),macroFacetPosDy=dfdy(in.wpos);\n    float2 macroCoatingUv=in.uv;\n    float2 opticalUv = in.uv;"))||
       (buildMsl && !replaceAppearanceAnchor(m,"    rough = clamp(rough, 0.045, 1.0);",
           "    rough = clamp(rough, 0.045, 1.0);\n    float2 macroFacet=macroMicrofacetField(in.uv,macroFacetUvDx,macroFacetUvDy,macroAppearance.metric,macroAppearance.keys);\n    rough=macroRefineRoughness(rough,macroFacet.x);\n    float3 macroOptics=macroOpticsField(in.uv,macroFacetUvDx,macroFacetUvDy,macroAppearance.metric,macroAppearance.keys);\n    float macroCoating=macroCoatingWeight(macroCoatingUv,macroFacetUvDx,macroFacetUvDy,macroAppearance.metric,macroAppearance.keys);\n    if(macroCoating>0.0f){\n        float3 layerBase=base.rgb;\n        macroApplyCoating(layerBase,rough,metallic,macroAppearance.keys.z>>24u,macroCoating);\n        base.rgb=layerBase;macroFacet.y*=1.0f-macroCoating;macroOptics.yz*=1.0f-macroCoating;\n    }"))||
       (buildMsl && !replaceAppearanceAnchor(m,"    float3 spec = D * vis * F * ndl * 3.14159265;",
           "    float3 spec = D * vis * F * ndl * 3.14159265;\n    if(macroFacet.y>0.0f)\n        spec=macroMicrofacetDirect(D,vis,rough,macroFacet.y,n,H,L,V,\n            macroFacetPosDx,macroFacetPosDy,macroFacetUvDx,macroFacetUvDy,macroAppearance.keys)*F*ndl*3.14159265f;")))return false;
    // The existing metal workflow, shadowing and direct diffuse remain
    // authoritative. No independent scattering lobe or scene-color read.
    if(!replaceAppearanceAnchor(g,"    vec3 F0 = mix(vec3(0.04), base.rgb, metallic);",
           "    vec3 F0 = mix(vec3(macroOpticsF0(macroOptics)), base.rgb, metallic);")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float3 F0 = mix(float3(0.04), base.rgb, metallic);",
           "    float3 F0 = mix(float3(macroOpticsF0(macroOptics)), base.rgb, metallic);"))||
       !replaceAppearanceAnchor(g,"    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);",
           "    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);\n    F=macroOpticsFresnel(F,macroOptics,max(dot(L,H),0.0),metallic);")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);",
           "    float3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);\n    F=macroOpticsFresnel(F,macroOptics,max(dot(L,H),0.0f),metallic);"))||
       !replaceAppearanceAnchor(g,"    vec3 direct = sun * ndl * sh;",
           "    vec3 direct = sun * ndl * sh;\n    if(thin==0.0&&m_uv1.z<=0.0&&macroOptics.z>0.0)direct*=macroOpticsDiffuse(macroOptics,ndl,ndv);")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float3 direct = sun * ndl * sh;",
           "    float3 direct = sun * ndl * sh;\n    if(thin==0.0f&&m.uv1.z<=0.0f&&macroOptics.z>0.0f)direct*=macroOpticsDiffuse(macroOptics,ndl,ndv);")))return false;
    if(!replaceAppearanceAnchor(g,"void main() {",sedimentReliefSource(false)+"\nvoid main() {")||
       (buildMsl && !replaceAppearanceAnchor(m,"fragment float4 fs_main(",sedimentReliefSource(true)+"\nfragment float4 fs_main("))||
       !replaceAppearanceAnchor(g,"    vec2 macroFacet=macroMicrofacetField(",
           "    n=macroSedimentNormal(n,macroCoatingUv,macroFacetUvDx,macroFacetUvDy,macroFacetPosDx,macroFacetPosDy,macro_metric,macro_detail,macro_keys);\n    vec2 macroFacet=macroMicrofacetField(")||
       (buildMsl && !replaceAppearanceAnchor(m,"    float2 macroFacet=macroMicrofacetField(",
           "    n=macroSedimentNormal(n,macroCoatingUv,macroFacetUvDx,macroFacetUvDy,macroFacetPosDx,macroFacetPosDy,macroAppearance.metric,macroAppearance.detail,macroAppearance.keys);\n    float2 macroFacet=macroMicrofacetField(")))return false;
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}

// GLSL-only path does not require or generate a Metal source.
inline bool injectAppearanceShaders(std::string& fs,std::string& msl) {
    return injectAppearanceShaders(fs,msl,true);
}
inline bool injectAppearanceGlsl(std::string& fs) {
    std::string unused;
    return injectAppearanceShaders(fs,unused,false);
}

} // namespace aiverse::render::macro
