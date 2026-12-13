#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridDiffuseTransport.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridIrradianceQuery {
 float normal[4];
 uint32_t identity[4]; // revision low/high, frame, max age
 uint32_t range[4]; // candidate offset/count
};
static_assert(sizeof(HybridIrradianceQuery)==48);
inline constexpr char hybridIrradianceBody[]=R"S(
 if(i>=counts.x)return;
 Query q=queries[i];vec4 result=vec4(0.0);
 float len=length(q.normal.xyz);
 if(len>0.0&&len<3.402823e38&&q.range.x<=counts.z&&q.range.y<=counts.z-q.range.x&&q.range.y<=counts.w){
 vec3 n=q.normal.xyz/len;
 float norm=abs(n.x)+abs(n.y)+abs(n.z);
 uint selected=0xffffffffu;float total=0.0;vec3 mean=vec3(0.0);
 for(uint j=0u;j<q.range.y;++j){
  Candidate c=candidates[q.range.x+j];
  if(c.index>=counts.y||c.cascade>selected||!(c.weight>0.0&&c.weight<=1.0&&c.visibility>0.0&&c.visibility<=1.0))continue;
  vec3 local=vec3(0.0);float sum=0.0;bool complete=true;
  for(uint k=0u;k<6u;++k){
   float w=max(0.0,n[k/2u]*(k%2u==0u?1.0:-1.0))/norm;
   if(w<=0.0)continue;
   Probe p=probes[c.index].lobes[k];
   if(!hybridProbeValid(p.radiance,p.identity,q.identity.xy,q.identity.z,q.identity.w)){complete=false;break;}
   float next=sum+w;local=local*(sum/next)+min(p.radiance.xyz,vec3(1e20))*(w/next);sum=next;
  }
  if(!complete||sum<=0.0)continue;
  if(c.cascade<selected){selected=c.cascade;total=0.0;mean=vec3(0.0);}
  float w=c.weight*c.visibility,next=total+w;
  if(!(next>0.0))continue;
  mean=mean*(total/next)+local*(w/next);total=next;
 }
 if(total>0.0)result=vec4(mean*3.14159265359,min(total,1.0));
 }
 outputIrradiance[i]=result;
)S";
inline std::string hybridIrradianceGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Probe{vec4 radiance;uvec4 identity;};
struct Directional{Probe lobes[6];};
struct Query{vec4 normal;uvec4 identity,range;};
struct Candidate{uint index,cascade,pad0,pad1;float weight,visibility,pad2,pad3;};
layout(std430,binding=0) readonly buffer Probes{Directional probes[];};
layout(std430,binding=1) readonly buffer Queries{Query queries[];};
layout(std430,binding=2) readonly buffer Candidates{Candidate candidates[];};
layout(std430,binding=3) writeonly buffer Output{vec4 outputIrradiance[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
)S")+hybridRadianceSampleMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridIrradianceBody+"}";
}
inline std::string hybridIrradianceMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
#define uvec2 uint2
struct Probe{float4 radiance;uint4 identity;};
struct Directional{Probe lobes[6];};
struct Query{float4 normal;uint4 identity,range;};
struct Candidate{uint index,cascade,pad0,pad1;float weight,visibility,pad2,pad3;};
)S"))+hybridRadianceSampleMath+AIVERSE_MSL_SOURCE(R"S(
kernel void integrateIrradiance(const device Directional* probes [[buffer(0)]],const device Query* queries [[buffer(1)]],const device Candidate* candidates [[buffer(2)]],device float4* outputIrradiance [[buffer(3)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S")+hybridIrradianceBody+"}";
}
inline gfx::ComputeHandle createHybridIrradiance(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridIrradianceMetal(),g=hybridIrradianceGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="GI irradiance";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;
 return dev.createCompute(d);
}
inline bool dispatchHybridIrradiance(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer probes,HybridLightingBuffer queries,HybridLightingBuffer candidates,HybridLightingBuffer output,const uint32_t (&counts)[4],uint64_t budget){
 static_assert(sizeof(HybridIrradianceQuery)==sizeof(HybridProbeQuery));
 return dispatchHybridProbeSample(dev,p,probes,queries,candidates,output,counts,budget);
}
// Six-axis cosine-weighted approximation, exact for constant radiance only
// (below clamp). Not an unbiased hemisphere integral. Host supplies spatial
// candidates, independently established visibility and consistent revisions.
}
