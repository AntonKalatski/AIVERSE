#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfClipLookup.h"
#include "LumaWeaveHybridSdfGpuVolumeTrace.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfClipTraceParams {
 uint32_t counts[4]; // rays, levels, pages, slots
 uint32_t limits[4]; // steps, words, expected revision low/high
 float settings[4]; // Lipschitz, additional error, reserved
};
static_assert(sizeof(SdfClipTraceParams)==48);
inline constexpr char sdfClipTraceBody[]=R"S(
 if(i>=counts.x)return;
 Ray ray=rays[i];float t=0.0,v=0.0;uint status=0u,steps=0u;
 vec3 dir=ray.directionEpsilon.xyz;float len=length(dir);
 if(len>0.0&&len<3.402823e38&&ray.originMax.w>=0.0&&ray.originMax.w<3.402823e38&&ray.directionEpsilon.w>0.0){
 dir/=len;
 for(uint j=0u;j<limits.x;++j){
  steps=j+1u;bool found=false;float step=0.0;
  vec3 p=ray.originMax.xyz+dir*t;
  for(uint l=0u;l<counts.y;++l){
   Level level=levels[l];uint page;vec3 local;
   if(!sdfLookupLevel(p,level.originVoxel,level.layout,counts.z,page,local))continue;
   Page pg=pages[page];
   uvec4 expected=identities[page];
   if(pg.identity.x!=expected.x||pg.identity.y!=expected.y||pg.identity.z!=expected.z)continue;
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
   v=sdfTrilinear(s[0],s[1],s[2],s[3],s[4],s[5],s[6],s[7],f);
   step=sdfUnifiedSafeStep(v,error,settings.x,pg.identity.w);
   found=true;break;
  }
  if(!found)break;
  if(step<=ray.directionEpsilon.w){status=1u;break;}
  if(step>ray.originMax.w-t){t=ray.originMax.w;status=2u;break;}
  if(!(t+step>t))break;
  t+=step;if(j+1u==limits.x)status=3u;
 }
 }
 hits[i].distanceValue=vec4(t,v,0.0,0.0);hits[i].status=uvec4(status,steps,0u,0u);
)S";
inline std::string sdfClipTraceGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Ray{vec4 originMax,directionEpsilon;};
struct Hit{vec4 distanceValue;uvec4 status;};
struct Level{vec4 originVoxel;uvec4 layout;};
struct Page{uvec4 identity,metadata;};
layout(std430,binding=0) readonly buffer Words{uint words[];};
layout(std430,binding=1) readonly buffer Rays{Ray rays[];};
layout(std430,binding=2) writeonly buffer Hits{Hit hits[];};
layout(std430,binding=3) readonly buffer Levels{Level levels[];};
layout(std430,binding=4) readonly buffer Pages{Page pages[];};
layout(std430,binding=5) readonly buffer Identities{uvec4 identities[];};
layout(std430,binding=6) readonly buffer Revisions{uint expectedRevisions[];};
layout(std140,binding=8) uniform Params{uvec4 counts,limits;vec4 settings;};
#define FLOAT(x) uintBitsToFloat(x)
)S")+sdfUnifiedSampleGLSL()+sdfClipLookupGLSL()+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+sdfClipTraceBody+"}";
}
inline std::string sdfClipTraceMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Ray{float4 originMax,directionEpsilon;};
struct Hit{float4 distanceValue;uint4 status;};
struct Level{float4 originVoxel;uint4 layout;};
struct Page{uint4 identity,metadata;};
struct Params{uint4 counts,limits;float4 settings;};
#define FLOAT(x) as_type<float>(x)
)S"))+sdfUnifiedSampleMetal()+sdfClipLookupMetal()+AIVERSE_MSL_SOURCE(R"S(
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
kernel void traceClip(const device uint* words [[buffer(0)]],const device Ray* rays [[buffer(1)]],device Hit* hits [[buffer(2)]],const device Level* levels [[buffer(3)]],const device Page* pages [[buffer(4)]],const device uint4* identities [[buffer(5)]],const device uint* expectedRevisions [[buffer(6)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=u.counts,limits=u.limits;float4 settings=u.settings;
)S")+sdfClipTraceBody+"}";
}
// Requires globally certified distance bounds, uniform brick cell count,
// immutable slots and independent expected identity and revision arrays. No local-only
// distance estimates: steps may cross brick boundaries.
}
