#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridRadianceCache.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridDirectionalProbe {
 HybridRadianceProbe lobes[6];
};
struct alignas(16) HybridProbeUpdate {
 float radianceWeight[4],direction[4];
 uint32_t identity[4]; // revision low/high, frame, reserved
};
static_assert(sizeof(HybridDirectionalProbe)==192);
static_assert(sizeof(HybridProbeUpdate)==48);
// One invocation owns one probe. Updates are pre-binned into disjoint
// contiguous ranges by host; no atomic float accumulation required.
inline constexpr char hybridDirectionalUpdateBody[]=R"S(
 if(i>=counts.x)return;
 uvec2 range=ranges[i];
 if(range.x>counts.y||range.y>counts.y-range.x||range.y>counts.z)return;
 for(uint j=0u;j<range.y;++j){
  Update u=updates[range.x+j];
  vec4 r=u.radianceWeight;vec3 d=u.direction.xyz;
  float len=length(d);
  if(!(len>0.0&&len<3.402823e38&&r.w>0.0&&r.w<3.402823e38&&
   r.x>=0.0&&r.y>=0.0&&r.z>=0.0&&r.x<3.402823e38&&r.y<3.402823e38&&r.z<3.402823e38)||
   (u.identity.x==0u&&u.identity.y==0u)||u.identity.z==0u)continue;
  d/=len;
  for(uint k=0u;k<6u;++k){
   float w=max(0.0,d[k/2u]*(k%2u==0u?1.0:-1.0))*r.w;
   if(!(w>0.0))continue;
   Probe p=probes[i].lobes[k];
   if(p.identity.y>u.identity.y||(p.identity.y==u.identity.y&&p.identity.x>u.identity.x))continue;
   bool same=p.identity.x==u.identity.x&&p.identity.y==u.identity.y;
   if(same&&p.identity.z>u.identity.z)continue;
   if(!same)p.radiance=vec4(0.0);
   w=min(w,settings.x);
   float old=min(max(p.radiance.w,0.0),settings.x-w),sum=old+w;
   p.radiance=vec4(p.radiance.xyz*(old/sum)+r.xyz*(w/sum),sum);
   p.identity=u.identity;probes[i].lobes[k]=p;
  }
 }
)S";
inline std::string hybridDirectionalUpdateGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Probe{vec4 radiance;uvec4 identity;};
struct Directional{Probe lobes[6];};
struct Update{vec4 radianceWeight,direction;uvec4 identity;};
layout(std430,binding=0) buffer Probes{Directional probes[];};
layout(std430,binding=1) readonly buffer Updates{Update updates[];};
layout(std430,binding=2) readonly buffer Ranges{uvec2 ranges[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridDirectionalUpdateBody+"}";
}
inline std::string hybridDirectionalUpdateMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
struct Probe{float4 radiance;uint4 identity;};
struct Directional{Probe lobes[6];};
struct Update{float4 radianceWeight,direction;uint4 identity;};
struct Params{uint4 counts;float4 settings;};
kernel void updateDirectional(device Directional* probes [[buffer(0)]],const device Update* updates [[buffer(1)]],const device uint2* ranges [[buffer(2)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S"))+hybridDirectionalUpdateBody+"}";
}
// Six cosine-weighted directional means, not spherical harmonics or a
// complete irradiance estimator. Host initializes probes and validates
// finite positive max weight, range payload and revision consistency.
}
