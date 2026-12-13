#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiLightCandidates.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiShadowRay {float origin[4]{},direction[4]{};uint32_t source[4]{};};
static_assert(sizeof(DdgiShadowRay)==48);
inline std::string ddgiShadowQueueSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct Candidate {float4 origin,direction,irradiance;};
struct Ray {float4 origin,direction;uint4 source;};
kernel void ddgiShadowQueue(device const Candidate* candidates [[buffer(0)]],
 device Ray* rays [[buffer(1)]],device atomic_uint* counter [[buffer(2)]],
 constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define RESERVE() atomic_fetch_add_explicit(counter,1u,memory_order_relaxed)
#define U4 uint4
)S"):R"S(#version 450
struct Candidate {vec4 origin,direction,irradiance;};
struct Ray {vec4 origin,direction;uvec4 source;};
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer C {Candidate candidates[];};
layout(std430,binding=13) writeonly buffer R {Ray rays[];};
layout(std430,binding=14) buffer Count {uint counter;};
layout(std140,binding=16) uniform U {uvec4 u;};
#define RESERVE() atomicAdd(counter,1u)
#define U4 uvec4
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.x)return;
 Candidate c=candidates[i];
 if(!(c.origin.w>0.0&&c.direction.w>0.0&&c.irradiance.w>0.0))return;
 if(!(dot(c.irradiance.xyz,c.irradiance.xyz)>0.0))return;
 uint slot=RESERVE();if(slot>=u.y)return;
 Ray r;r.origin=c.origin;r.direction=c.direction;r.source=U4(i,0u,0u,0u);rays[slot]=r;
}
#undef RESERVE
#undef U4
)S";
}
inline gfx::ComputeHandle createDdgiShadowQueuePipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiShadowQueueSource(true),g=ddgiShadowQueueSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI shadow queue";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
// Counter records attempted reservations; consumer must clamp to queue capacity.
// Caller owns actual capacities and ordered resource lifetime.
inline bool dispatchDdgiShadowQueue(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle candidates,
 gfx::BufferHandle rays,gfx::BufferHandle counter,uint32_t count,uint32_t candidateCapacity,uint32_t queueCapacity,uint64_t maxPairs){
 if(!pipeline.valid()||!count||count>candidateCapacity||count>maxPairs||!queueCapacity||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={candidates,rays,counter};
 for(int i=0;i<3;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 uint32_t zero=0;if(!d.updateStorageBufferChecked(counter,&zero,sizeof zero))return false;
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<3;++i)d.setComputeBuffer(i,h[i]);
 uint32_t u[]={count,queueCapacity,0,0};d.setComputeUniforms(u,sizeof u);
 return d.dispatchChecked(count,1);
}
}
