#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridDirectionalRadiance.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridProbeQuery {
 float direction[4];
 uint32_t identity[4]; // revision low/high, frame, max age
 uint32_t range[4]; // candidate offset/count
};
struct alignas(16) HybridProbeCandidate {
 uint32_t index, cascade, pad0,pad1;
 float weight,visibility,pad2,pad3;
};
static_assert(sizeof(HybridProbeQuery)==48);
static_assert(sizeof(HybridProbeCandidate)==32);
inline constexpr char hybridDirectionalSampleBody[]=R"S(
 if(i>=counts.x)return;
 Query q=queries[i];vec4 result=vec4(0.0);
 float len=length(q.direction.xyz);
 if(len>0.0&&len<3.402823e38&&q.range.x<=counts.z&&q.range.y<=counts.z-q.range.x&&q.range.y<=counts.w){
 vec3 d=q.direction.xyz/len;
 uint selected=0xffffffffu;float total=0.0;vec3 mean=vec3(0.0);
 for(uint j=0u;j<q.range.y;++j){
  Candidate c=candidates[q.range.x+j];
  if(c.index>=counts.y||c.cascade>selected||!(c.weight>0.0&&c.weight<=1.0&&c.visibility>0.0&&c.visibility<=1.0))continue;
  vec3 local=vec3(0.0);float wsum=0.0;
  for(uint k=0u;k<6u;++k){
   Probe p=probes[c.index].lobes[k];
   if(!hybridProbeValid(p.radiance,p.identity,q.identity.xy,q.identity.z,q.identity.w))continue;
   float w=max(0.0,d[k/2u]*(k%2u==0u?1.0:-1.0));
   if(w<=0.0)continue;
   float next=wsum+w;local=local*(wsum/next)+p.radiance.xyz*(w/next);wsum=next;
  }
  if(wsum<=0.0)continue;
  if(c.cascade<selected){selected=c.cascade;total=0.0;mean=vec3(0.0);}
  float w=c.weight*c.visibility*min(wsum,1.0),next=total+w;
  if(!(next>0.0))continue;
  mean=mean*(total/next)+local*(w/next);total=next;
 }
 if(total>0.0)result=vec4(mean,min(total,1.0));
 }
 outputRadiance[i]=result;
)S";
inline std::string hybridDirectionalSampleGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Probe{vec4 radiance;uvec4 identity;};
struct Directional{Probe lobes[6];};
struct Query{vec4 direction;uvec4 identity,range;};
struct Candidate{uint index,cascade,pad0,pad1;float weight,visibility,pad2,pad3;};
layout(std430,binding=0) readonly buffer Probes{Directional probes[];};
layout(std430,binding=1) readonly buffer Queries{Query queries[];};
layout(std430,binding=2) readonly buffer Candidates{Candidate candidates[];};
layout(std430,binding=3) writeonly buffer Output{vec4 outputRadiance[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
)S")+hybridRadianceSampleMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridDirectionalSampleBody+"}";
}
inline std::string hybridDirectionalSampleMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
#define uvec2 uint2
struct Probe{float4 radiance;uint4 identity;};
struct Directional{Probe lobes[6];};
struct Query{float4 direction;uint4 identity,range;};
struct Candidate{uint index,cascade,pad0,pad1;float weight,visibility,pad2,pad3;};
)S"))+hybridRadianceSampleMath+AIVERSE_MSL_SOURCE(R"S(
kernel void sampleDirectional(const device Directional* probes [[buffer(0)]],const device Query* queries [[buffer(1)]],const device Candidate* candidates [[buffer(2)]],device float4* outputRadiance [[buffer(3)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S")+hybridDirectionalSampleBody+"}";
}
// Host supplies spatial weights and independently established visibility.
// Finest valid cascade wins. Zero alpha denotes unavailable radiance.
// This is a directional approximation, not a certified irradiance integral.
}
