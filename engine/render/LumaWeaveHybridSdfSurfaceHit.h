#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfClipTrace.h"
#include "LumaWeaveHybridSdfGpuRefine.h"
namespace aiverse::render::hybrid {
inline constexpr char sdfSurfaceSampleBody[]=R"S(
  for(uint l=0u;l<counts.y;++l){
   Level level=levels[l];uint page;vec3 local;
   if(!sdfLookupLevel(p,level.originVoxel,level.layout,counts.z,page,local))continue;
   Page pg=pages[page];
   uvec4 expected=identities[page];
   if(pg.identity.x!=expected.x||pg.identity.y!=expected.y||pg.identity.z!=expected.z)continue;
   if(pg.identity.w!=5u)continue;
   if(!sdfLookupPageValid(pg.identity,pg.metadata,uvec2(expected.w,expectedRevisions[page]),counts.w))continue;
   uint cells=level.layout.z;if(cells<4u||cells>32u)continue;
   uint n=cells+3u,wp=(n*n*n+1u)/2u;
   if(pg.identity.x>=limits.y/wp)continue;
   uint offset=pg.identity.x*wp;
   float scale=FLOAT(pg.metadata.x),error=FLOAT(pg.metadata.y)+settings.y;
   if(!(error>=0.0&&error<3.402823e38))continue;
   uvec3 b=uvec3(floor(local));vec3 f=local-vec3(b);
   if(b.x>=n-1u||b.y>=n-1u||b.z>=n-1u)continue;
   float s[8];bool ok=true;
   for(uint k=0u;k<8u;++k){
    uint x=b.x+(k&1u),y=b.y+((k>>1u)&1u),z=b.z+((k>>2u)&1u);
    uint index=x+n*(y+n*z);
    if(!sdfDecodeSample(words[offset+index/2u],index%2u,pg.identity.w,scale,s[k])){ok=false;break;}
   }
   if(!ok)continue;
   float v=sdfTrilinear(s[0],s[1],s[2],s[3],s[4],s[5],s[6],s[7],f);
   return vec2(v-error,v+error);
  }

 return vec2(1.0,-1.0);
)S";
inline constexpr char sdfSurfaceHitBody[]=R"S(
 if(i>=counts.x)return;
 Ray ray=rays[i];Hit input=hits[i];
 vec3 dir=ray.directionEpsilon.xyz;float len=length(dir);
 float t=input.distanceValue.x;
 vec3 normal=vec3(0.0);uint flags=0u;
 float lo=max(0.0,t-settings.z),hi=min(ray.originMax.w,t+settings.z);
 if(input.status.x==1u&&len>0.0&&len<3.402823e38&&hi>lo&&settings.w>0.0){
 dir/=len;
 vec2 a=SAMPLE(ray.originMax.xyz+dir*lo),b=SAMPLE(ray.originMax.xyz+dir*hi);
 if(sdfRefineBracket(a,b)){
 flags=1u;
 for(uint j=0u;j<limits.z;++j){
  float m=lo+(hi-lo)*0.5;
  if(!(m>lo&&m<hi)||hi-lo<=ray.directionEpsilon.w)break;
  vec2 v=SAMPLE(ray.originMax.xyz+dir*m);
  uint decision=sdfRefineDecision(a,b,v);
  if(decision==1u){lo=m;a=v;}else if(decision==2u){hi=m;b=v;}else break;
 }
 t=lo+(hi-lo)*0.5;
 if(hi-lo<=ray.directionEpsilon.w)flags|=2u;
 vec3 p=ray.originMax.xyz+dir*t;
 float h=settings.w;
 if(sdfRefineNormal(SAMPLE(p+vec3(h,0,0)),SAMPLE(p-vec3(h,0,0)),
 SAMPLE(p+vec3(0,h,0)),SAMPLE(p-vec3(0,h,0)),SAMPLE(p+vec3(0,0,h)),SAMPLE(p-vec3(0,0,h)),0.25,normal))flags|=4u;
 }
 }
 hits[i].distanceValue=vec4(t,normal);
 hits[i].status=uvec4(input.status.x,input.status.y,flags,0u);
)S";
inline std::string sdfSurfaceHitGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Ray{vec4 originMax,directionEpsilon;};
struct Hit{vec4 distanceValue;uvec4 status;};
struct Level{vec4 originVoxel;uvec4 layout;};
struct Page{uvec4 identity,metadata;};
layout(std430,binding=0) readonly buffer Words{uint words[];};
layout(std430,binding=1) readonly buffer Rays{Ray rays[];};
layout(std430,binding=2) buffer Hits{Hit hits[];};
layout(std430,binding=3) readonly buffer Levels{Level levels[];};
layout(std430,binding=4) readonly buffer Pages{Page pages[];};
layout(std430,binding=5) readonly buffer Identities{uvec4 identities[];};
layout(std430,binding=6) readonly buffer Revisions{uint expectedRevisions[];};
layout(std140,binding=8) uniform Params{uvec4 counts,limits;vec4 settings;};
#define FLOAT(x) uintBitsToFloat(x)
)S")+sdfUnifiedSampleGLSL()+sdfClipLookupGLSL()+sdfGpuRefineGLSL()+"\nvec2 sampleSigned(vec3 p){\n"+sdfSurfaceSampleBody+"}\n#define SAMPLE(p) sampleSigned(p)\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+sdfSurfaceHitBody+"}";
}
inline std::string sdfSurfaceHitMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Ray{float4 originMax,directionEpsilon;};
struct Hit{float4 distanceValue;uint4 status;};
struct Level{float4 originVoxel;uint4 layout;};
struct Page{uint4 identity,metadata;};
struct Params{uint4 counts,limits;float4 settings;};
#define FLOAT(x) as_type<float>(x)
)S"))+sdfUnifiedSampleMetal()+sdfClipLookupMetal()+sdfGpuRefineMetal()+R"S(
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
inline float2 sampleSigned(float3 p,const device uint* words,const device Level* levels,const device Page* pages,const device uint4* identities,const device uint* expectedRevisions,uint4 counts,uint4 limits,float4 settings){
)S"+sdfSurfaceSampleBody+AIVERSE_MSL_SOURCE(R"S(
}
#define SAMPLE(p) sampleSigned(p,words,levels,pages,identities,expectedRevisions,counts,limits,settings)
kernel void refineClip(const device uint* words [[buffer(0)]],const device Ray* rays [[buffer(1)]],device Hit* hits [[buffer(2)]],const device Level* levels [[buffer(3)]],const device Page* pages [[buffer(4)]],const device uint4* identities [[buffer(5)]],const device uint* expectedRevisions [[buffer(6)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=u.counts,limits=u.limits;float4 settings=u.settings;
)S")+sdfSurfaceHitBody+"}";
}
// Requires globally certified distance bounds, uniform brick cell count,
// immutable slots and independent expected identity and revision arrays. No local-only
// distance estimates: steps may cross brick boundaries.
}
