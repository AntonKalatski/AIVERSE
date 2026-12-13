#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "../gfx/Gfx.h"
namespace aiverse::render::hybrid {
inline gfx::ComputeHandle createFallbackArgsPipeline(gfx::Device& d){
 if(!d.supportsGpuComputeIndirect()||!d.gpuHealthy())return {};
 const char* m=AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
kernel void fallbackArgs(device const uint* count [[buffer(0)]],device uint* args [[buffer(1)]],constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i!=0)return;uint n=min(count[0],u.x);args[0]=max(1u,(n+63u)/64u);args[1]=1;args[2]=1;
}
)S");
 const char* g=R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Count {uint count;};
layout(std430,binding=1) buffer Args {uint args[];};
layout(std140,binding=8) uniform U {uvec4 u;};
void main(){if(gl_GlobalInvocationID.x!=0u)return;uint n=min(count,u.x);args[0]=max(1u,(n+63u)/64u);args[1]=1u;args[2]=1u;}
)S";
 gfx::ComputeDesc desc{};desc.msl=m;desc.glsl=g;desc.label="LumaWeave fallback indirect args";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 return d.createCompute(desc);
}
inline gfx::BufferHandle allocateFallbackArgs(gfx::Device& d){
 if(!d.supportsGpuComputeIndirect())return {};
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Indirect;desc.usage=gfx::Usage::Dynamic;
 desc.size=12;desc.label="LumaWeave fallback indirect args";return d.createBuffer(desc);
}
inline bool dispatchFallbackArgs(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle count,gfx::BufferHandle args,uint32_t capacity){
 if(!pipeline.valid()||!count.valid()||!args.valid()||count.id==args.id||!capacity||capacity>UINT32_MAX-63u||!d.gpuHealthy()||!d.supportsGpuComputeIndirect())return false;
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 uint32_t u[4]={capacity,0,0,0};
 d.setComputeBuffer(0,count);d.setComputeBuffer(1,args);d.setComputeUniforms(u,sizeof u);
 return d.dispatchChecked(1,1);
}
}
