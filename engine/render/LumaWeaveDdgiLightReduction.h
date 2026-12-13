#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiShadowResolve.h"
namespace aiverse::render::hybrid {
// Two float4 records per surfel: RGB sum + known energy, then total energy.
// One output per surfel in the current light batch, not a complete cache publication.
inline std::string ddgiLightReductionSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V3 float3
#define V4 float4
struct Candidate {float4 origin,direction,irradiance;};
kernel void ddgiReduce(device const Candidate* candidates [[buffer(0)]],
 device const float* visibility [[buffer(1)]],device float4* result [[buffer(2)]],
 constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
#define V3 vec3
#define V4 vec4
struct Candidate {vec4 origin,direction,irradiance;};
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer C {Candidate candidates[];};
layout(std430,binding=13) readonly buffer V {float visibility[];};
layout(std430,binding=14) writeonly buffer R {vec4 result[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.x)return;
 V3 sum=V3(0.0);float known=0.0,total=0.0;
 for(uint j=0u;j<u.y;++j){
  uint k=i*u.y+j;Candidate c=candidates[k];
  if(c.origin.w<=0.0)continue;
  V3 e=max(c.irradiance.xyz,V3(0.0));
  float energy=dot(e,V3(0.2126,0.7152,0.0722));total+=energy;
  float v=visibility[k];
  if(v>=0.0&&v<=1.0){known+=energy;sum+=e*v;}
 }
 result[i*2u]=V4(sum,known);result[i*2u+1u]=V4(total,0.0,0.0,0.0);
}
)S";
}
inline gfx::ComputeHandle createDdgiLightReductionPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiLightReductionSource(true),g=ddgiLightReductionSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI irradiance reduction";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiLightReduction(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle candidates,
 gfx::BufferHandle visibility,gfx::BufferHandle output,uint32_t surfaces,uint32_t lights,
 uint32_t candidateCapacity,uint32_t visibilityCapacity,uint32_t outputCapacity,uint64_t maxPairs){
 uint64_t pairs=uint64_t(surfaces)*lights;
 if(!pipeline.valid()||!pairs||pairs>UINT32_MAX||pairs>maxPairs||pairs>candidateCapacity||
 pairs>visibilityCapacity||uint64_t(surfaces)*2>outputCapacity||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={candidates,visibility,output};
 for(int i=0;i<3;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<3;++i)d.setComputeBuffer(i,h[i]);
 uint32_t u[]={surfaces,lights,0,0};d.setComputeUniforms(u,sizeof u);return d.dispatchChecked(surfaces,1);
}
}
