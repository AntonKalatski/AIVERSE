// Vulkan (GLSL 450, SPIR-V) versions of the LumaWeave screen kernels and the
// HDR compositor. Same algorithms as the Metal sources (LumaWeaveFullscreen /
// Pbr / Denoise / HdrComposite); the C++ owner is LumaWeaveScreenMetal, which
// binds these on the Vulkan TextureResources compute layout:
//   storage images 0..3, sampled images 4..11, buffers 12..15, uniforms 16.
// Buffers: 12 lights, 13 clusters + candidate indices (one buffer: the
// candidates follow the dims.w cells as packed uints), 14 BVH triangles,
// 15 BVH nodes. Depth reconstruction honours DeviceInfo::clipDepthZeroToOne
// through control.w (1 = zero-to-one NDC depth, 0 = GL -1..1).
#pragma once
#include "GiGpuBvhVulkanReliefShader.h"
#include "GiGpuBvhVulkanTerrainShader.h"

namespace aiverse::render::luma_vk {

#if defined(__EMSCRIPTEN__)
// Vulkan storage buffers/images and compute dispatch are unavailable on WebGL.
#define AIVERSE_GLSL_LUMA_VK_SCREEN_COMMON ""
#define AIVERSE_GLSL_LUMA_VK_LIGHTS_PREFIX ""
#define AIVERSE_GLSL_LUMA_VK_RAYQUERY_PREFIX ""
#define AIVERSE_GLSL_LUMA_VK_RAYQUERY_SUFFIX ""
#define AIVERSE_GLSL_LUMA_VK_RAYQUERY ""
#define AIVERSE_GLSL_LUMA_VK_CLUSTERS ""
#define AIVERSE_GLSL_LUMA_VK_LIGHTS ""
#define AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON ""
#define AIVERSE_GLSL_LUMA_VK_DIRECT_BODY ""
#define AIVERSE_GLSL_LUMA_VK_DENOISE_BODY ""
inline constexpr const char* kDirect = "";
inline constexpr const char* kDirectPbr = "";
inline constexpr const char* kDirectPbrStatus = "";
inline constexpr const char* kDirectPbrAlpha = "";
inline constexpr const char* kDirectPbrAlphaStatus = "";
inline constexpr const char* kDirectPbrRelief = "";
inline constexpr const char* kDirectPbrReliefStatus = "";
inline constexpr const char* kDirectPbrTerrainRelief = "";
inline constexpr const char* kDirectPbrTerrainReliefStatus = "";
inline constexpr const char* kDenoise = "";
inline constexpr const char* kDenoisePbr = "";
#else
#define AIVERSE_GLSL_LUMA_VK_SCREEN_COMMON R"GLSL(
struct LumaScreenParams {
    mat4 invVP;
    vec4 eye;          // xyz world, w = texture-Y inverted relative to NDC
    vec4 resolution;   // output W/H, scene W/H
    vec4 origin;
    vec4 cellSize;
    uvec4 dims;        // nx, ny, nz, cell count
    uvec4 limits;      // lights, candidate refs, pixels, samples
    uvec4 control;     // BVH nodes, temporal seed, output width, zero-to-one depth
    mat4 prevVP;       // Exact half-res shadows: the view of the previous ratio pass
    vec4 prevEye;      // its eye; w = 1 when its ratio is history for this one
};
float depthAt(sampler2D depth,vec2 projectedUv,bool flipY) {
    vec2 readUv=flipY?vec2(projectedUv.x,1.0-projectedUv.y):projectedUv;
    return texture(depth,clamp(readUv,vec2(0.0),vec2(1.0))).r;
}
float ndcDepth(float depth,LumaScreenParams p) {
    return p.control.w!=0u?depth:depth*2.0-1.0;
}
vec3 lumaWorld(vec2 uv,float depth,LumaScreenParams p) {
    vec4 h=p.invVP*vec4(uv*2.0-1.0,ndcDepth(depth,p),1.0);
    return h.xyz/max(abs(h.w),1e-8)*(h.w<0.0?-1.0:1.0);
}
vec3 lumaNormal(vec2 uv,float center,sampler2D depth,LumaScreenParams p) {
    vec2 dx=vec2(1.0/max(p.resolution.z,1.0),0.0);
    vec2 dy=vec2(0.0,1.0/max(p.resolution.w,1.0));
    vec3 origin=lumaWorld(uv,center,p);
    vec3 tangent=lumaWorld(clamp(uv+dx,0.0,1.0),depthAt(depth,uv+dx,p.eye.w>0.5),p)-origin;
    vec3 bitangent=lumaWorld(clamp(uv+dy,0.0,1.0),depthAt(depth,uv+dy,p.eye.w>0.5),p)-origin;
    vec3 n=cross(tangent,bitangent);
    float length2=dot(n,n);
    if(length2<1e-10)return vec3(0.0,1.0,0.0);
    n*=inversesqrt(length2);
    if(dot(n,p.eye.xyz-origin)<0.0)n=-n;
    return n;
}
)GLSL"

// Sources, candidate lookup and the shared BVH shadow query (same intersection
// as GiGpuBvhMetalShader.h / the GI Vulkan kernel).
#define AIVERSE_GLSL_LUMA_VK_LIGHTS_PREFIX R"GLSL(
struct LumaLight {
    vec4 positionRadius, colorIntensity, directionCone, settings;
    uvec4 identity; // key lo, key hi, kind, indirect-GI flag
};
struct Tri { vec4 a, b, c, albedo; };
struct Node { vec4 lo, hi; uvec4 meta; };
layout(set=0,binding=12,std430) readonly buffer Lights { LumaLight lights[]; };
layout(set=0,binding=13,std430) readonly buffer Cells { uvec4 cellData[]; };
layout(set=0,binding=14,std430) readonly buffer Triangles { Tri triangles[]; };
layout(set=0,binding=15,std430) readonly buffer Nodes { Node nodes[]; };
layout(set=0,binding=16,std140) uniform Params { LumaScreenParams p; };
uint candidate(uint k) {
    uint index=p.dims.x*p.dims.y*p.dims.z+k/4u;
    return cellData[index][k%4u];
}
// Kinds 0 point, 1 spot, 2 sphere, 3 tube (same as LumaWeaveMetalCommon.h).
vec3 lumaLightPoint(LumaLight l,vec3 receiver) {
    vec3 c=l.positionRadius.xyz;
    if(l.identity.z!=3u)return c;
    float h=l.directionCone.w;
    return c+l.directionCone.xyz*clamp(dot(receiver-c,l.directionCone.xyz),-h,h);
}
float lumaSourceRadius(LumaLight l) { return l.identity.z>=2u?l.settings.w:0.0; }
vec3 directUnshadowed(LumaLight l,vec3 receiver,vec3 normal) {
    vec3 toLight=lumaLightPoint(l,receiver)-receiver;
    float d2=dot(toLight,toLight);
    float radius=l.positionRadius.w;
    if(d2<=0.0001 || d2>=radius*radius || l.colorIntensity.w<=0.0)return vec3(0.0);
    float d=sqrt(d2);
    vec3 L=toLight/d;
    float sr=lumaSourceRadius(l);
    d2=max(d2,sr*sr);
    float ndl=max(0.0,dot(normal,L));
    if(ndl==0.0)return vec3(0.0);
    float angular=1.0;
    if(l.identity.z==1u) {
        float cone=dot(l.directionCone.xyz,-L);
        float outer=l.directionCone.w;
        if(cone<=outer)return vec3(0.0);
        float inner=l.settings.x;
        if(inner>outer)angular=clamp((cone-outer)/(inner-outer),0.0,1.0);
    }
    float attenuation=1.0-d2/(radius*radius);
    attenuation=attenuation*attenuation/(1.0+d2);
    return l.colorIntensity.xyz*(l.colorIntensity.w*ndl*angular*attenuation);
}
float importance(vec3 rgb,float bias) {
    return max(0.0,dot(rgb,vec3(0.2126,0.7152,0.0722)))*bias;
}
uint nextRandom(inout uint seed) {
    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
    return seed;
}
// Shadow-ray target on an area source (twin of LumaWeaveMetalCommon.h lumaShadowTarget).
vec3 lumaShadowTarget(LumaLight l,vec3 receiver,inout uint rng) {
    vec3 c=lumaLightPoint(l,receiver);
    if(l.identity.z==3u) {
        float t=float(nextRandom(rng))*(2.0/4294967296.0)-1.0;
        c=l.positionRadius.xyz+l.directionCone.xyz*(t*l.directionCone.w);
    }
    float sr=lumaSourceRadius(l);
    if(sr>0.0) {
        float z=float(nextRandom(rng))*(2.0/4294967296.0)-1.0;
        float a=float(nextRandom(rng))*(6.283185307/4294967296.0);
        float r=sqrt(max(0.0,1.0-z*z))*sr;
        c+=vec3(r*cos(a),z*sr,r*sin(a));
    }
    return c;
}
// Same target from three given uniforms (stratified sampling), and R2 low-discrepancy points.
vec3 lumaShadowTargetU(LumaLight l,vec3 receiver,vec3 u) {
    vec3 c=lumaLightPoint(l,receiver);
    if(l.identity.z==3u)c=l.positionRadius.xyz+l.directionCone.xyz*((u.x*2.0-1.0)*l.directionCone.w);
    float sr=lumaSourceRadius(l);
    if(sr>0.0) {
        float z=u.y*2.0-1.0,a=u.z*6.283185307,r=sqrt(max(0.0,1.0-z*z))*sr;
        c+=vec3(r*cos(a),z*sr,r*sin(a));
    }
    return c;
}
vec3 lumaR2(uint n){return fract(vec3(0.5)+vec3(0.8191725134,0.6710436067,0.5497004779)*float(n));}
)GLSL"

// The same traversal source is also used by the native ray acceptance
// fixture. The including shader supplies Tri/Node arrays and p.control.
#define AIVERSE_GLSL_LUMA_VK_RAYQUERY_PREFIX R"GLSL(
bool hitsBox(vec3 o,vec3 d,float radius,Node node) {
    if(any(greaterThan(node.lo.xyz,node.hi.xyz)))return false;
    float entry=0.0,exit=radius;
    for(int axis=0;axis<3;++axis) {
        float q=o[axis],v=d[axis],mn=node.lo[axis],mx=node.hi[axis];
        if(abs(v)<1e-10) {
            if(q<mn || q>mx)return false;
            continue;
        }
        float t0=(mn-q)/v,t1=(mx-q)/v;
        if(t0>t1){float t=t0;t0=t1;t1=t;}
        entry=max(entry,t0);exit=min(exit,t1);
        if(entry>exit)return false;
    }
    return true;
}
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
uint alphaHeaderNode(){
#if defined(LUMAWEAVE_GPU_CASTER_STATUS)
    return p.control.x+1u;
#else
    return p.control.x;
#endif
}
uint alphaWord(uint index) {
    return nodes[alphaHeaderNode()+1u+index/4u].meta[index%4u];
}
float alphaFloat(uint index) {
    return uintBitsToFloat(alphaWord(index));
}
int alphaAddress(int i,int extent,bool repeat) {
    if(!repeat)return clamp(i,0,extent-1);
    int m=i%extent;return m<0?m+extent:m;
}
float alphaTexel(uint level,int x,int y,uint flags) {
    uint w=alphaWord(level),h=alphaWord(level+1u);
    x=alphaAddress(x,int(w),(flags&4u)!=0u);
    y=alphaAddress(y,int(h),(flags&8u)!=0u);
    uint index=uint(y)*w+uint(x);
    uint bits=alphaWord(alphaWord(level+2u)+index/4u);
    return float((bits>>(8u*(index%4u)))&255u)*(1.0/255.0);
}
float alphaLevel(uint level,vec2 uv,uint flags) {
    uv.x=(flags&4u)!=0u?uv.x-floor(uv.x):clamp(uv.x,0.0,1.0);
    uv.y=(flags&8u)!=0u?uv.y-floor(uv.y):clamp(uv.y,0.0,1.0);
    vec2 dim=vec2(float(alphaWord(level)),float(alphaWord(level+1u)));
    if((flags&3u)==0u) {
        ivec2 i=ivec2(floor(uv*dim));
        return alphaTexel(level,i.x,i.y,flags);
    }
    vec2 pos=uv*dim-0.5;
    ivec2 i=ivec2(floor(pos));vec2 f=pos-vec2(i);
    float a=mix(alphaTexel(level,i.x,i.y,flags),alphaTexel(level,i.x+1,i.y,flags),f.x);
    float b=mix(alphaTexel(level,i.x,i.y+1,flags),alphaTexel(level,i.x+1,i.y+1,flags),f.x);
    return mix(a,b,f.y);
}
// Explicit ray-cone policy: world-space receiver footprint grows toward
// the source radius. Estimate projected UV gradients on the hit plane.
float alphaMip(vec3 e1,vec3 e2,vec3 direction,vec2 du,vec2 dv,vec2 dim,
                   float hit,float limit,vec2 cone) {
    vec3 n=cross(e1,e2);float n2=dot(n,n);
    if(n2<=1e-20)return 0.0;
    vec3 gu=(cross(e2,n)*du.x+cross(n,e1)*dv.x)/n2;
    vec3 gv=(cross(e2,n)*du.y+cross(n,e1)*dv.y)/n2;
    float radius=mix(max(cone.x,0.0),max(cone.y,0.0),clamp(hit/max(limit,1e-6),0.0,1.0));
    float oblique=max(abs(dot(n,direction))/sqrt(n2),0.1);
    float rho=radius*2.0*max(length(gu)*dim.x,length(gv)*dim.y)/oblique;
    return isnan(rho)||isinf(rho)?32.0:log2(max(1.0,rho));
}
// Standalone MACRO3: same seed, jitter, fade and bounded 3x3 ellipsoids
// as MacroAnalytic.h. Base footprint only; ray cone is not raster derivatives.
uint lumaGrainMix(uint x){
    x^=x>>16u;x*=0x7feb352du;x^=x>>15u;x*=0x846ca68bu;x^=x>>16u;return x;
}
float lumaGrainRandom(uint seed,ivec2 cell,uint channel){
    uint h=lumaGrainMix(seed^lumaGrainMix(uint(cell.x))^
        lumaGrainMix(uint(cell.y)^0xa942d51bu)^lumaGrainMix(channel));
    return float(h>>8u)*(1.0/16777215.0);
}
float lumaGrainDistance(uint triangle,float u,float v,float baseHit,float limit,
                  vec2 cone,vec3 e1,vec3 e2,vec3 direction){
    if(triangle>=nodes[alphaHeaderNode()].meta.y)return baseHit;
    uint at=triangle*12u;
    if(alphaWord(at)!=0xfffffffeu)return baseHit;
    uint profile=alphaWord(at+7u);
    uint seed=alphaWord(profile);
    float cell=alphaFloat(profile+1u),lo=alphaFloat(profile+2u),
          hi=alphaFloat(profile+3u),height=alphaFloat(profile+4u),
          aspect=alphaFloat(profile+5u),density=alphaFloat(profile+6u);
    vec2 a=vec2(alphaFloat(at+1u),alphaFloat(at+2u)),
         b=vec2(alphaFloat(at+3u),alphaFloat(at+4u)),
         c=vec2(alphaFloat(at+5u),alphaFloat(at+6u));
    vec2 du=b-a,dv=c-a;
    float jac=du.x*dv.y-du.y*dv.x;
    if(abs(jac)<max(length(du)*length(dv),1e-30)*1e-4)return baseHit;
    vec3 U=(e1*dv.y-e2*du.y)/jac,V=(e2*du.x-e1*dv.x)/jac;
    if(abs(dot(U,U)-1.0)>0.02||abs(dot(V,V)-1.0)>0.02||abs(dot(U,V))>0.02)return baseHit;
    U=normalize(U);V=normalize(V-U*dot(U,V));
    vec3 face=cross(e1,e2);float n2=dot(face,face);
    if(!(n2>1e-20))return baseHit;
    vec3 N=face/sqrt(n2);
    if(abs(dot(normalize(cross(U,V)),N))<0.995)return baseHit;
    vec3 dir=vec3(dot(-direction,U),dot(-direction,V),dot(-direction,N));
    if(!(!any(isnan(dir))&&!any(isinf(dir)))||dir.z<0.6||abs(dot(dir,dir)-1.0)>1e-3)return baseHit;
    vec2 lattice=(a*(1.0-u-v)+b*u+c*v)/cell;
    if(!(!any(isnan(lattice))&&!any(isinf(lattice)))||max(abs(lattice.x),abs(lattice.y))>=1048576.0)return baseHit;
    float t=clamp(baseHit/max(limit,1e-6),0.0,1.0);
    float radius=cone.x+(cone.y-cone.x)*t;
    float fp=max(max((2.0*radius/dir.z)/cell,
        max(abs(lattice.x),abs(lattice.y))*0.0000002384185791015625),1e-8);
    float fade=smoothstep(2.0,8.0,hi/cell/fp),h=height/cell*fade;
    if(!(h>1e-6))return baseHit;
    float maxRay=(baseHit-0.001)/cell;
    vec2 floored=floor(lattice),frac=lattice-floored;
    ivec2 origin=ivec2(floored);
    float best=0.0;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
        ivec2 key=origin+ivec2(x,y);
        if(density<1.0&&lumaGrainRandom(seed,key,0u)>=density)continue;
        vec2 jitter=vec2(0.35)+0.3*vec2(lumaGrainRandom(seed,key,1u),lumaGrainRandom(seed,key,2u));
        vec2 centre=vec2(float(x),float(y))+jitter-frac;
        float ru=0.5*(lo+(hi-lo)*lumaGrainRandom(seed,key,3u))/cell;
        float rv=ru*(aspect+(1.0-aspect)*lumaGrainRandom(seed,key,4u));
        if(ru<=1e-6||rv<=1e-6)continue;
        vec3 radii=vec3(ru,rv,h),q=vec3(-centre,0.0)/radii,d=dir/radii;
        float aa=dot(d,d),bb=dot(q,d),cc=dot(q,q)-1.0,disc=bb*bb-aa*cc;
        if(!(disc>=0.0&&aa>0.0))continue;
        float hit=(-bb+sqrt(disc))/aa;
        if(hit>best&&hit<maxRay)best=hit;
    }
    float corrected=baseHit-best*cell;
    return corrected>0.001&&corrected<=baseHit?corrected:baseHit;
}
)GLSL"
#define AIVERSE_GLSL_LUMA_VK_RAYQUERY_SUFFIX R"GLSL(
bool alphaAccept(uint triangle,float u,float v,float hit,float limit,vec2 cone,
                      vec3 e1,vec3 e2,vec3 direction) {
    uvec4 header=nodes[alphaHeaderNode()].meta;
    if(triangle>=header.y)return false;
    uint at=triangle*12u;
    uint image=alphaWord(at);
    if(image==0xffffffffu||image==0xfffffffeu)return true;
#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)
    if(image==0xfffffffcu)return true;
#endif
#if defined(LUMAWEAVE_RELIEF_VISIBILITY)
    if(image==0xfffffffdu)return true;
#endif
    if(image>=header.z)return false;
    uint desc=header.y*12u+image*4u;
    uint levels=alphaWord(desc),count=alphaWord(desc+1u),flags=alphaWord(desc+2u);
    vec2 a=vec2(alphaFloat(at+1u),alphaFloat(at+2u));
    vec2 b=vec2(alphaFloat(at+3u),alphaFloat(at+4u));
    vec2 c=vec2(alphaFloat(at+5u),alphaFloat(at+6u));
    vec2 uv=a*(1.0-u-v)+b*u+c*v;
    float va=clamp(alphaFloat(at+7u)*(1.0-u-v)+alphaFloat(at+8u)*u+
                    alphaFloat(at+9u)*v,0.0,1.0);
    float lod=0.0;
    if((flags&3u)==2u&&count>1u){
        vec2 dim=vec2(float(alphaWord(levels)),float(alphaWord(levels+1u)));
        lod=clamp(alphaMip(e1,e2,direction,b-a,c-a,dim,hit,limit,cone),0.0,float(count-1u));
    }
    uint low=uint(floor(lod)),high=min(low+1u,count-1u);
    float alpha=alphaLevel(levels+low*4u,uv,flags);
    if(high!=low)alpha=mix(alpha,alphaLevel(levels+high*4u,uv,flags),lod-float(low));
    return alpha*va*alphaFloat(at+10u)>=alphaFloat(at+11u);
}
#endif
float traceDistance(vec3 origin,vec3 direction,float limit,uint nodeCount
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
                    ,vec2 cone
#endif
                    ) {
    float best=limit;
    if(nodeCount==0u)return best;
#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)
    if(nodeCount!=p.control.x||!lumaTerrainPacketValid())return best;
#endif
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
    float padding=nodes[alphaHeaderNode()].lo.x;
#else
    float padding=0.0;
#endif
    uint stack[64];
    uint top=1u;stack[0]=0u;
    while(top!=0u) {
        uint nodeIndex=stack[--top];
        if(nodeIndex>=nodeCount)continue;
        Node node=nodes[nodeIndex];
        if(!hitsBox(origin,direction,best+padding,node))continue;
        uint count=node.meta.w;
        if(count!=0u) {
#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)
            // Bound even the GPU-authored leaf range before indexing the
            // triangle SSBO or the relative coverage directory.
            uint total=nodes[alphaHeaderNode()].meta.y;
            if(node.meta.z>total||count>total-node.meta.z)continue;
#endif
            for(uint j=node.meta.z;j<node.meta.z+count;++j) {
                Tri t=triangles[j];
                vec3 e1=t.b.xyz-t.a.xyz,e2=t.c.xyz-t.a.xyz;
                vec3 crossD=cross(direction,e2);
                float det=dot(e1,crossD);
                if(abs(det)<1e-10)continue;
                float inv=1.0/det;
                vec3 s=origin-t.a.xyz;
                float u=dot(s,crossD)*inv;
                const float edgeEpsilon=5e-7; if(u < -edgeEpsilon || u > 1.0+edgeEpsilon)continue;
                vec3 q=cross(s,e1);
                float v=dot(direction,q)*inv;
                if(v < -edgeEpsilon || u+v > 1.0+edgeEpsilon)continue;
                float hit=dot(e2,q)*inv;
                if(hit>0.001 && hit<best+padding){
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
                    if(!alphaAccept(j,u,v,hit,limit,cone,e1,e2,direction))continue;
#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)
                    if(alphaWord(j*12u)==0xfffffffcu)
                        hit=lumaTerrainDistance(j,u,v,hit,limit,cone,t.a.xyz,e1,e2,direction);
                    else
#endif
#if defined(LUMAWEAVE_RELIEF_VISIBILITY)
                    if(alphaWord(j*12u)==0xfffffffdu)
                        hit=lumaReliefDistance(j,u,v,hit,limit,cone,e1,e2,direction);
                    else
#endif
                    if(padding>0.0)hit=lumaGrainDistance(j,u,v,hit,limit,cone,e1,e2,direction);
#endif
                    if(hit>0.001&&hit<best)best=hit;
                }
            }
        } else {
            uint children=node.meta.y==0xffffffffu?1u:2u;
            if(top+children<=64u) {
                if(children==2u)stack[top++]=node.meta.y;
                stack[top++]=node.meta.x;
            }
        }
    }
    return best;
}
)GLSL"
#define AIVERSE_GLSL_LUMA_VK_RAYQUERY \
    AIVERSE_GLSL_LUMA_VK_RAYQUERY_PREFIX AIVERSE_GLSL_GI_BVH_RELIEF \
    AIVERSE_GLSL_GI_BVH_TERRAIN AIVERSE_GLSL_LUMA_VK_RAYQUERY_SUFFIX

#define AIVERSE_GLSL_LUMA_VK_CLUSTERS R"GLSL(
// Cluster lookup: count of candidates and whether all lights apply.
void cellFor(vec3 world,out uint first,out uint count,out bool full) {
    vec3 grid=(world-p.origin.xyz)/p.cellSize.xyz;
    ivec3 cell=ivec3(floor(grid));
    full=any(lessThan(cell,ivec3(0)))||any(greaterThanEqual(cell,ivec3(p.dims.xyz)));
    first=0u;count=0u;
    // Bounded grid (cellSize.w = 1): it encloses every source's bounds, so
    // no light reaches a receiver outside it (no full scan there).
    if(full && p.cellSize.w>0.5){full=false;return;}
    if(!full) {
        uint id=uint(cell.x)+p.dims.x*(uint(cell.y)+p.dims.y*uint(cell.z));
        uvec4 entry=cellData[id];
        first=entry.x;count=entry.y;
        full=(entry.w&1u)!=0u;
    }
    if(full)count=p.limits.x;
}
)GLSL"

// Preserve the original complete lighting source macro for existing callers.
#define AIVERSE_GLSL_LUMA_VK_LIGHTS \
    AIVERSE_GLSL_LUMA_VK_LIGHTS_PREFIX AIVERSE_GLSL_LUMA_VK_RAYQUERY AIVERSE_GLSL_LUMA_VK_CLUSTERS
#define AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON \
    AIVERSE_GLSL_LUMA_VK_SCREEN_COMMON AIVERSE_GLSL_LUMA_VK_LIGHTS

// Screen direct (diffuse incident) or, with LUMAWEAVE_PBR, material-reflected GGX.
#define AIVERSE_GLSL_LUMA_VK_DIRECT_BODY R"GLSL(
layout(set=0,binding=0,rgba16f) writeonly uniform image2D outputImage;
layout(set=0,binding=4) uniform sampler2D sceneDepth;
// Exact estimator, half-resolution shadows (limits.y, same contract as LumaWeaveMetalScreenCommon.h):
// 1 = representative pixel per 2x2 block writes visibility ratio + eye distance, 2 = full-resolution
// shading scales the shadow casters by the distance-filtered ratio (own rays where none agrees).
layout(set=0,binding=8) uniform sampler2D shadowRatio;
ivec2 lumaShadowOffset(){return ivec2(int(p.control.y&1u),int((p.control.y>>1)&1u));}
float lumaShadowRatio(ivec2 pixel,float dist) {
    ivec2 size=textureSize(shadowRatio,0);
    vec2 h=vec2(pixel-lumaShadowOffset())*0.5;
    ivec2 b=ivec2(floor(h));
    vec2 f=h-vec2(b);
    float tolerance=0.02*dist+0.02;
    float sum=0.0,weight=0.0;
    // 4x4 half-resolution taps under a tent of radius 1.5 (3 full pixels), as on Metal.
    for(int k=0;k<16;++k) {
        ivec2 o=ivec2(k&3,k>>2)-ivec2(1);
        vec4 s=texelFetch(shadowRatio,clamp(b+o,ivec2(0),size-ivec2(1)),0);
        vec2 t=max(vec2(0.0),1.5-abs(vec2(o)-f));
        float w=t.x*t.y+0.001;
        if(s.x>=0.0 && abs(s.y-dist)<tolerance){sum+=s.x*w;weight+=w;}
    }
    return weight>0.05?sum/weight:-1.0;
}
bool lumaShadowVisibleAt(vec3 target,vec3 world,vec3 normal,vec2 cone) {
    vec3 start=world+normal*0.02;
    vec3 ray=target-start;
    float distance=length(ray);
    if(distance<=0.05)return true;
    float limit=distance-0.03;
    return !(traceDistance(start,ray/distance,limit,p.control.x
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
                          ,cone
#endif
                          )<limit);
}
bool lumaShadowVisible(LumaLight l,vec3 world,vec3 normal,inout uint rng,vec2 cone) {
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
    vec3 target=lumaLightPoint(l,world+normal*0.02);
#else
    vec3 target=lumaShadowTarget(l,world+normal*0.02,rng);
#endif
    return lumaShadowVisibleAt(target,world,normal,cone);
}
#if defined(LUMAWEAVE_PBR)
layout(set=0,binding=5) uniform sampler2D surfaceMaterial;
layout(set=0,binding=6) uniform sampler2D surfaceNormal;
layout(set=0,binding=7) uniform sampler2D receiverDepth;
vec3 lumaPbrReflected(LumaLight l,vec3 q,vec3 n,vec3 v,vec3 base,float metallic,float rough) {
    vec3 cosineRadiance=directUnshadowed(l,q,n);
    if(all(lessThanEqual(cosineRadiance,vec3(0.0))))return vec3(0.0);
    vec3 toLight=lumaLightPoint(l,q)-q;
    float dist2=dot(toLight,toLight);
    if(dist2<=0.0001)return vec3(0.0);
    vec3 L=toLight*inversesqrt(dist2);
    float ndl=max(dot(n,L),0.0),ndv=max(dot(n,v),0.0);
    if(ndl<=1e-5 || ndv<=1e-5)return vec3(0.0);
    vec3 halfVector=v+L;
    float h2=dot(halfVector,halfVector);
    if(h2<=1e-8)return vec3(0.0);
    vec3 H=halfVector*inversesqrt(h2);
    float ndh=max(dot(n,H),0.0),vdh=max(dot(v,H),0.0);
    float alpha=max(0.045,rough);
    // Area source: widen the lobe by its angular size and keep its energy.
    float sr=lumaSourceRadius(l);
    float widened=clamp(alpha+sr*inversesqrt(dist2)*0.5,0.045,1.0);
    float energy=(alpha*alpha)/(widened*widened);
    alpha=widened;
    float a=alpha*alpha,a2=a*a;
    float d=ndh*ndh*(a2-1.0)+1.0;
    float D=energy*a2/(3.141592653589793*d*d);
    float k=(alpha+1.0)*(alpha+1.0)*0.125;
    float G=(ndl/(ndl*(1.0-k)+k))*(ndv/(ndv*(1.0-k)+k));
    vec3 F0=mix(vec3(0.04),base,metallic);
    vec3 F=F0+(1.0-F0)*pow(max(1.0-vdh,0.0),5.0); // GLSL pow is undefined for x<0 (vdh can round above 1)
    vec3 diffuse=base*(1.0-metallic)*(1.0-F)*(1.0/3.141592653589793);
    vec3 specular=(D*G*F)/max(4.0*ndl*ndv,1e-5);
    return cosineRadiance*(diffuse+specular);
}
#endif
void main() {
    uint i=gl_GlobalInvocationID.x;
    if(i>=p.limits.z)return;
    ivec2 pixel=ivec2(int(i%p.control.z),int(i/p.control.z));
#if defined(LUMAWEAVE_GPU_CASTER_STATUS)
    // The final physical node is a service record, not a traversal node.
    // No receiver/ray access before the exact accepted status.
    if(p.control.x==0u||p.control.x>=uint(nodes.length())||
       nodes[p.control.x].meta.x!=0x80000000u){
        imageStore(outputImage,pixel,vec4(0));return;
    }
#endif
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)
    if(!lumaTerrainPacketValid()){
#elif defined(LUMAWEAVE_RELIEF_VISIBILITY)
    if(!lumaReliefHeaderValid()){
#else
    if(p.control.x==0u||alphaHeaderNode()>=uint(nodes.length())||
       nodes[alphaHeaderNode()].meta.x!=0x414c5048u){
#endif
        imageStore(outputImage,pixel,vec4(0));return;
    }
#endif
    uint shadowMode=p.limits.w==0u?p.limits.y:0u;
    ivec2 outPixel=pixel;
    if(shadowMode==1u)pixel=min(pixel*2+lumaShadowOffset(),ivec2(p.resolution.xy)-ivec2(1));
    vec2 uv=(vec2(pixel)+0.5)/p.resolution.xy;
    bool flipped=p.eye.w>0.5;
    float d=depthAt(sceneDepth,uv,flipped);
    if(d>=0.99999 || d<=0.0){imageStore(outputImage,outPixel,vec4(0.0));return;}
    if(p.limits.x==0u){imageStore(outputImage,outPixel,vec4(0,0,0,d));return;}
    vec3 world=lumaWorld(uv,d,p);
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
    float pixelRadius=0.5*max(length(lumaWorld(uv+vec2(1.0/p.resolution.x,0),d,p)-world),
                              length(lumaWorld(uv+vec2(0,1.0/p.resolution.y),d,p)-world));
    if(isnan(pixelRadius)||isinf(pixelRadius)){imageStore(outputImage,outPixel,vec4(0));return;}
#else
    const float pixelRadius=0.0;
#endif
#if defined(LUMAWEAVE_PBR)
    float receiverZ=depthAt(receiverDepth,uv,flipped);
    if(receiverZ>=0.99999 || abs(receiverZ-d)>0.008){imageStore(outputImage,outPixel,vec4(0,0,0,d));return;}
    vec2 readUv=flipped?vec2(uv.x,1.0-uv.y):uv;
    vec4 material=texture(surfaceMaterial,readUv);
    vec4 surface=texture(surfaceNormal,readUv);
    float n2=dot(surface.xyz,surface.xyz);
    if(n2<0.25 || any(isnan(surface)) || any(isinf(surface))){imageStore(outputImage,outPixel,vec4(0,0,0,d));return;}
    vec3 normal=surface.xyz*inversesqrt(n2);
    vec3 base=clamp(material.rgb,vec3(0.0),vec3(1.0));
    float metallic=clamp(material.a,0.0,1.0);
    float rough=clamp(surface.w,0.045,1.0);
    vec3 V=p.eye.xyz-world;
    float v2=dot(V,V);
    if(v2<1e-8){imageStore(outputImage,outPixel,vec4(0,0,0,d));return;}
    V*=inversesqrt(v2);
#define LUMA_RADIANCE(l) lumaPbrReflected(l,world,normal,V,base,metallic,rough)
#else
    vec3 normal=lumaNormal(uv,d,sceneDepth,p);
#define LUMA_RADIANCE(l) directUnshadowed(l,world,normal)
#endif
    uint first,count;bool full;
    cellFor(world,first,count,full);
    if(p.limits.w==0u) {
        // Exact estimator (samples = 0): every candidate light is evaluated
        // and shadow-casting ones trace their own ray. Deterministic, no
        // light sampling noise and no temporal history needed.
        uint shadowRng=(i+1u)*2654435761u ^ (p.control.y+1u)*2246822519u;
        if(shadowRng==0u)shadowRng=1u;
        float eyeDistance=length(p.eye.xyz-world);
        if(shadowMode==1u) {
            // Area-light points: R2 over frames, offset per pixel; averaged by the reprojected history.
            uint pixelHash=(uint(outPixel.x)*73856093u)^(uint(outPixel.y)*19349663u)^0x9e3779b9u;
            if(pixelHash==0u)pixelHash=1u;
            vec3 offset=vec3(float(nextRandom(pixelHash)),float(nextRandom(pixelHash)),
                             float(nextRandom(pixelHash)))*(1.0/4294967296.0);
            uint frame=p.control.y&1023u;
            float lit=0.0,total=0.0;
            for(uint j=0u;j<count;++j) {
                uint id=full?j:candidate(first+j);
                if(id>=p.limits.x)continue;
                LumaLight l=lights[id];
                if(!(l.settings.z>0.5))continue;
                float w=importance(LUMA_RADIANCE(l),1.0);
                if(!(w>0.0))continue;
                total+=w;
                vec3 u=fract(offset+lumaR2(frame+id*7u));
                if(lumaShadowVisibleAt(lumaShadowTargetU(l,world+normal*0.02,u),world,normal,vec2(pixelRadius,lumaSourceRadius(l))))lit+=w;
            }
            float ratio=total>0.0?lit/total:-1.0;
            if(ratio>=0.0 && p.prevEye.w>0.5) {   // reprojected history at the same surface point
                vec4 c=p.prevVP*vec4(world,1.0);
                if(c.w>1e-5) {
                    vec2 puv=c.xy/c.w*0.5+0.5;
                    if(all(greaterThan(puv,vec2(0.0))) && all(lessThan(puv,vec2(1.0)))) {
                        ivec2 size=textureSize(shadowRatio,0);
                        vec4 h=texelFetch(shadowRatio,min(ivec2(puv*p.resolution.xy*0.5),size-ivec2(1)),0);
                        float expected=length(world-p.prevEye.xyz);
                        if(h.x>=0.0 && abs(h.y-expected)<0.02*expected+0.02)ratio=mix(h.x,ratio,0.15);
                    }
                }
            }
            imageStore(outputImage,outPixel,vec4(ratio,eyeDistance,0.0,0.0));
            return;
        }
        bool split=shadowMode==2u;
        vec3 exact=vec3(0.0),shadowed=vec3(0.0);
        for(uint j=0u;j<count;++j) {
            uint id=full?j:candidate(first+j);
            if(id>=p.limits.x)continue;
            LumaLight l=lights[id];
            vec3 c=LUMA_RADIANCE(l);
            if(!(max(c.r,max(c.g,c.b))>0.0))continue;
            if(l.settings.z>0.5 && p.control.x!=0u) {
                if(split){shadowed+=c;continue;}
                if(!lumaShadowVisible(l,world,normal,shadowRng,vec2(pixelRadius,lumaSourceRadius(l))))continue;
            }
            exact+=c;
        }
        if(split && max(shadowed.r,max(shadowed.g,shadowed.b))>0.0) {
            float ratio=lumaShadowRatio(pixel,eyeDistance);
            if(ratio>=0.0) exact+=shadowed*ratio;
            else for(uint j=0u;j<count;++j) {   // no agreeing neighbour: own rays
                uint id=full?j:candidate(first+j);
                if(id>=p.limits.x)continue;
                LumaLight l=lights[id];
                if(!(l.settings.z>0.5))continue;
                vec3 c=LUMA_RADIANCE(l);
                if(!(max(c.r,max(c.g,c.b))>0.0))continue;
                if(lumaShadowVisible(l,world,normal,shadowRng,vec2(pixelRadius,lumaSourceRadius(l))))exact+=c;
            }
        }
        imageStore(outputImage,outPixel,vec4(clamp(exact,vec3(0.0),vec3(65504.0)),d));
        return;
    }
    float totalWeight=0.0;
    for(uint j=0u;j<count;++j) {
        uint id=full?j:candidate(first+j);
        if(id>=p.limits.x)continue;
        LumaLight l=lights[id];
        totalWeight+=importance(LUMA_RADIANCE(l),l.settings.y);
    }
    if(!(totalWeight>0.0) || isinf(totalWeight)){imageStore(outputImage,outPixel,vec4(0,0,0,d));return;}
    uint rng=(i+1u)*747796405u ^ (p.control.y+1u)*2891336453u;
    if(rng==0u)rng=1u;
    vec3 direct=vec3(0.0);
    for(uint s=0u;s<p.limits.w;++s) {
        float target=float(nextRandom(rng))*(1.0/4294967296.0)*totalWeight;
        float weight=0.0,cumulative=0.0;
        vec3 contribution=vec3(0.0);
        LumaLight selected=lights[0];
        for(uint j=0u;j<count;++j) {
            uint id=full?j:candidate(first+j);
            if(id>=p.limits.x)continue;
            LumaLight l=lights[id];
            vec3 c=LUMA_RADIANCE(l);
            float w=importance(c,l.settings.y);
            if(w<=0.0)continue;
            cumulative+=w;
            if(target<cumulative || j==count-1u){weight=w;selected=l;contribution=c;break;}
        }
        if(weight<=0.0)continue;
        bool blocked=false;
        if(selected.settings.z>0.5 && p.control.x!=0u) {
            vec3 start=world+normal*0.02;
            vec3 ray=lumaShadowTarget(selected,start,rng)-start;
            float distance=length(ray);
            if(distance>0.05) {
                float limit=distance-0.03;
                blocked=traceDistance(start,ray/distance,limit,p.control.x
#if defined(LUMAWEAVE_ALPHA_VISIBILITY)
                    ,vec2(pixelRadius,lumaSourceRadius(selected))
#endif
                    )<limit;
            }
        }
        if(!blocked)direct+=contribution*(totalWeight/weight);
    }
    direct/=max(1.0,float(p.limits.w));
    imageStore(outputImage,outPixel,vec4(clamp(direct,vec3(0.0),vec3(65504.0)),d));
}
)GLSL"

inline constexpr const char* kDirect =
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;
inline constexpr const char* kDirectPbr = "#define LUMAWEAVE_PBR 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

inline constexpr const char* kDirectPbrStatus = "#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

inline constexpr const char* kDirectPbrAlpha = "#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

inline constexpr const char* kDirectPbrAlphaStatus = "#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

// ALR2 uses distinct magic. The refit variant checks the existing
// mirrored status node before the following sidecar header.
inline constexpr const char* kDirectPbrRelief = "#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

inline constexpr const char* kDirectPbrReliefStatus = "#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

// Distinct staged ALR3 consumers. The status variant keeps the existing
// mirrored status service node and four production SSBO bindings.
inline constexpr const char* kDirectPbrTerrainRelief = "#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n#define LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;
inline constexpr const char* kDirectPbrTerrainReliefStatus = "#define LUMAWEAVE_GPU_CASTER_STATUS 1\n#define LUMAWEAVE_PBR 1\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n#define LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY 1\n"
    AIVERSE_GLSL_LUMA_VK_DIRECT_COMMON AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;

// Spatial edge-aware 3x3 + temporal reprojected history (Metal LumaWeaveDenoise).
#define AIVERSE_GLSL_LUMA_VK_DENOISE_BODY R"GLSL(
layout(set=0,binding=16,std140) uniform Params {
    LumaScreenParams current;
    mat4 prevVP;
    vec4 history;   // previousValid, blend, normal dot, depth delta
    vec4 spatial;   // neighbour depth delta, RGB clamp, camera cut (< 0: exact passthrough), object velocity bound
};
layout(set=0,binding=0,rgba16f) writeonly uniform image2D filtered;
layout(set=0,binding=1,rgba16f) writeonly uniform image2D normals;
layout(set=0,binding=4) uniform sampler2D direct;
layout(set=0,binding=5) uniform sampler2D oldFiltered;
layout(set=0,binding=6) uniform sampler2D oldNormals;
layout(set=0,binding=7) uniform sampler2D sceneDepth;
#if defined(LUMAWEAVE_PBR_NORMALS)
layout(set=0,binding=8) uniform sampler2D surfaceNormal;
#endif
layout(set=0,binding=9) uniform sampler2D objectVelocity;
void main() {
    uint i=gl_GlobalInvocationID.x;
    if(i>=current.limits.z)return;
    int w=int(current.resolution.x),h=int(current.resolution.y);
    ivec2 pixel=ivec2(int(i)%w,int(i)/w);
    vec4 center=texelFetch(direct,pixel,0);
    float d=center.a;
    if(d>=0.99999 || d<=0.0) {
        imageStore(filtered,pixel,vec4(0.0));imageStore(normals,pixel,vec4(0.0));return;
    }
    vec2 uv=(vec2(pixel)+0.5)/current.resolution.xy;
    vec3 world=lumaWorld(uv,d,current);
    vec3 normal=lumaNormal(uv,d,sceneDepth,current);
#if defined(LUMAWEAVE_PBR_NORMALS)
    vec2 surfaceUv=current.eye.w>0.5?vec2(uv.x,1.0-uv.y):uv;
    ivec2 size=textureSize(surfaceNormal,0);
    ivec2 surfaceCoord=ivec2(clamp(surfaceUv*vec2(size),vec2(0.0),vec2(size-1)));
    vec3 received=texelFetch(surfaceNormal,surfaceCoord,0).xyz;
    if(dot(received,received)>0.25)normal=normalize(received);
#endif
    if(spatial.z<0.0) {
        // Exact (noise-free) input: no spatial blur, no temporal history.
        imageStore(filtered,pixel,vec4(max(center.rgb,vec3(0.0)),d));
        imageStore(normals,pixel,vec4(normal,d));
        return;
    }
    float sigma=max(spatial.x,1e-6);
    vec3 color=max(center.rgb,vec3(0.0));
    float sum=1.0;
    for(int yy=-1;yy<=1;++yy)for(int xx=-1;xx<=1;++xx) {
        if(xx==0&&yy==0)continue;
        ivec2 c=pixel+ivec2(xx,yy);
        if(c.x<0||c.y<0||c.x>=w||c.y>=h)continue;
        vec4 tap=texelFetch(direct,c,0);
        if(tap.a<=0.0 || tap.a>=0.99999)continue;
        float depthDelta=abs(d-tap.a);
        if(depthDelta>sigma*4.0)continue;
        float weight=exp(-depthDelta*depthDelta/(2.0*sigma*sigma))*((xx==0||yy==0)?0.8:0.55);
        color+=max(tap.rgb,vec3(0.0))*weight;
        sum+=weight;
    }
    color/=sum;
    if(history.x>0.5) {
        vec4 clip=prevVP*vec4(world,1.0);
        // Moving objects: object velocity replaces camera reprojection (Metal kernel).
        bool moved=false;
        vec2 movedUv=vec2(0.0);
        if(spatial.w>0.5) {
            vec2 velocityUv=current.eye.w>0.5?vec2(uv.x,1.0-uv.y):uv;
            vec4 v=texture(objectVelocity,velocityUv);
            if(v.b>0.5){moved=true;movedUv=uv-v.rg;}
        }
        if(clip.w>1e-5 || moved) {
            vec3 ndc=clip.w>1e-5?clip.xyz/clip.w:vec3(0.0);
            // History stores device depth; GL clip depth maps -1..1 to 0..1.
            float oldDepth=current.control.w!=0u?ndc.z:ndc.z*0.5+0.5;
            vec2 oldUv=moved?movedUv:ndc.xy*0.5+0.5;
            vec2 readUv=current.eye.w>0.5?vec2(oldUv.x,1.0-oldUv.y):oldUv;
            if(all(greaterThanEqual(readUv,vec2(0.0))) && all(lessThan(readUv,vec2(1.0))) &&
               (moved || (oldDepth>=0.0 && oldDepth<=1.0))) {
                ivec2 oldPixel=ivec2(readUv*current.resolution.xy);
                vec4 old=texelFetch(oldFiltered,oldPixel,0);
                vec4 oldNormal=texelFetch(oldNormals,oldPixel,0);
                float delta=abs(oldNormal.w-oldDepth);
                float nd=dot(normal,oldNormal.xyz);
                if(old.w>0.0 && old.w<0.99999 && (moved || delta<=history.w) && nd>=history.z) {
                    vec3 clampWidth=vec3(spatial.y)*(1.0+color);
                    vec3 historic=clamp(old.rgb,max(color-clampWidth,vec3(0.0)),color+clampWidth);
                    color=mix(color,historic,clamp(history.y,0.0,0.95));
                }
            }
        }
    }
    imageStore(filtered,pixel,vec4(max(color,vec3(0.0)),d));
    imageStore(normals,pixel,vec4(normal,d));
}
)GLSL"

inline constexpr const char* kDenoise =
    AIVERSE_GLSL_LUMA_VK_SCREEN_COMMON AIVERSE_GLSL_LUMA_VK_DENOISE_BODY;
inline constexpr const char* kDenoisePbr = "#define LUMAWEAVE_PBR_NORMALS 1\n"
    AIVERSE_GLSL_LUMA_VK_SCREEN_COMMON AIVERSE_GLSL_LUMA_VK_DENOISE_BODY;

#endif

// HDR additive compositor (GLSL ES 3.00 bodies for the GL / Vulkan RHI).
inline constexpr const char* kComposeVS = R"GLSL(
layout(location = 0) in vec2 a_pos;
out vec2 v_uv;
void main() { v_uv = a_pos * 0.5 + 0.5; gl_Position = vec4(a_pos, 0.0, 1.0); }
)GLSL";
inline constexpr const char* kComposeFS = R"GLSL(
layout(std140) uniform U0 { vec4 u_options; }; // flipY, depth tolerance, exposure, already reflected
uniform highp sampler2D tex0;  // low-resolution direct (alpha = device depth)
uniform highp sampler2D tex1;  // receiver material: baseColor, metallic
uniform highp sampler2D tex2;  // scene depth
uniform highp sampler2D tex3;  // receiver depth
in vec2 v_uv;
out vec4 o_color;
void main() {
    vec2 texUv = u_options.x > 0.5 ? vec2(v_uv.x, 1.0 - v_uv.y) : v_uv;
    float depth = texture(tex2, texUv).r;
    o_color = vec4(0.0);
    if (depth >= 0.99999) return;
    float receiverZ = texture(tex3, texUv).r;
    if (receiverZ >= 0.99999 || abs(receiverZ - depth) > max(u_options.y, 1e-5)) return;
    vec4 material = texture(tex1, texUv);
    vec3 diffuse = clamp(material.rgb, 0.0, 1.0) * (1.0 - clamp(material.a, 0.0, 1.0));
    if (u_options.w < 0.5 && all(lessThanEqual(diffuse, vec3(0.0)))) return;
    ivec2 size = textureSize(tex0, 0);
    vec2 uv = v_uv * vec2(size) - 0.5;   // direct light texels follow the projected uv (MSL twin)
    ivec2 base = ivec2(floor(uv));
    vec2 f = fract(uv);
    vec3 accumulated = vec3(0.0);
    float weightSum = 0.0;
    for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) {
        ivec2 coord = clamp(base + ivec2(x, y), ivec2(0), size - 1);
        vec4 value = texelFetch(tex0, coord, 0);
        if (value.a <= 0.0 || value.a >= 0.99999) continue;
        float delta = abs(depth - value.a);
        if (delta > u_options.y) continue;
        float depthWeight = 1.0 - delta / max(u_options.y, 1e-6);
        float bilinear = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
        float w = bilinear * depthWeight;
        accumulated += max(value.rgb, vec3(0.0)) * w;
        weightSum += w;
    }
    if (weightSum <= 0.0) return;
    vec3 irradiance = accumulated / weightSum;
    vec3 reflected = u_options.w > 0.5 ? irradiance * max(u_options.z, 0.0)
                                        : irradiance * diffuse * (1.0 / 3.14159265358979323846) * max(u_options.z, 0.0);
    o_color = vec4(max(reflected, vec3(0.0)), 0.0);
}
)GLSL";

} // namespace aiverse::render::luma_vk
