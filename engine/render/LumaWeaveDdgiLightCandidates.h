#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiGpuLights.h"
#include "../gfx/Gfx.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiGpuLightCandidate {float origin[4]{},direction[4]{},irradiance[4]{};};
static_assert(sizeof(DdgiGpuLightCandidate)==48);
struct alignas(16) DdgiLightCandidateUniforms {
 uint32_t counts[4]{}; // first surfel, surfel count, first light, light count
 float params[4]{}; // normal bias
};
inline std::string ddgiLightCandidatesSource(bool metal){
 return std::string(metal?"#include <metal_stdlib>\nusing namespace metal;\n":"#version 450\n")+ddgiGpuLightCandidateSource(metal)+(metal?AIVERSE_MSL_SOURCE(R"S(
struct Surface {float4 positionRadius,normal,albedo,direct,emissive;};
struct U {uint4 counts;float4 params;};
kernel void ddgiCandidates(device const Surface* surfaces [[buffer(0)]],device const DdgiLight* lights [[buffer(1)]],
 device DdgiLightCandidate* candidates [[buffer(2)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=u.counts.y*u.counts.w)return;
 Surface s=surfaces[u.counts.x+i/u.counts.w];
 candidates[i]=ddgiLightCandidate(s.positionRadius.xyz,s.normal.xyz,lights[u.counts.z+i%u.counts.w],u.params.x);
}
)S"):R"S(
struct Surface {vec4 positionRadius,normal,albedo,direct,emissive;};
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer S {Surface surfaces[];};
layout(std430,binding=13) readonly buffer L {DdgiLight lights[];};
layout(std430,binding=14) writeonly buffer C {DdgiLightCandidate candidates[];};
layout(std140,binding=16) uniform U {uvec4 counts;vec4 params;} u;
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=u.counts.y*u.counts.w)return;
 Surface s=surfaces[u.counts.x+i/u.counts.w];
 candidates[i]=ddgiLightCandidate(s.positionRadius.xyz,s.normal.xyz,lights[u.counts.z+i%u.counts.w],u.params.x);
}
)S");
}
inline gfx::ComputeHandle createDdgiLightCandidatesPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiLightCandidatesSource(true),g=ddgiLightCandidatesSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI light candidates";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiLightCandidates(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle surfaces,
 gfx::BufferHandle lights,gfx::BufferHandle candidates,const DdgiLightCandidateUniforms& u,
 uint32_t surfaceCapacity,uint32_t lightCapacity,uint32_t candidateCapacity,uint64_t maxPairs){
 uint64_t n=uint64_t(u.counts[1])*u.counts[3];
 if(!pipeline.valid()||!n||n>candidateCapacity||n>maxPairs||n>UINT32_MAX||
 uint64_t(u.counts[0])+u.counts[1]>surfaceCapacity||uint64_t(u.counts[2])+u.counts[3]>lightCapacity||
 !std::isfinite(u.params[0])||u.params[0]<=0||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={surfaces,lights,candidates};
 for(int i=0;i<3;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<3;++i)d.setComputeBuffer(i,h[i]);
 d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(uint32_t(n),1);
}
}
