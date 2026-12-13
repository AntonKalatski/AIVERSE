#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiLightReduction.h"
namespace aiverse::render::hybrid {
inline std::string ddgiLightAccumulationSource(bool metal,bool publish){
 std::string s=metal?"#include <metal_stdlib>\nusing namespace metal;\n#define V4 float4\n":"#version 450\nlayout(local_size_x=64) in;\n#define V4 vec4\n";
 if(!publish)return s+(metal?AIVERSE_MSL_SOURCE(R"S(
kernel void accumulate(device const float4* batch [[buffer(0)]],device float4* accum [[buffer(1)]],constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(
layout(std430,binding=12) readonly buffer B {vec4 batch[];};
layout(std430,binding=13) buffer A {vec4 accum[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.y)return;
 uint k=(u.x+i)*2u,j=i*2u;
 accum[k]=(u.z!=0u?V4(0.0):accum[k])+batch[j];
 accum[k+1u]=(u.z!=0u?V4(0.0):accum[k+1u])+batch[j+1u];
}
)S";
 return s+(metal?AIVERSE_MSL_SOURCE(R"S(
struct Surface {float4 positionRadius,normal,albedo,direct,emissive;};
kernel void publishLighting(device const float4* accum [[buffer(0)]],device const Surface* source [[buffer(1)]],device Surface* dst [[buffer(2)]],constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(
struct Surface {vec4 positionRadius,normal,albedo,direct,emissive;};
layout(std430,binding=12) readonly buffer A {vec4 accum[];};
layout(std430,binding=13) readonly buffer S {Surface source[];};
layout(std430,binding=14) writeonly buffer D {Surface dst[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.y)return;
 uint j=u.x+i,k=j*2u;Surface s=source[j];
 V4 a=accum[k];float total=accum[k+1u].x;
 float confidence=total>0.0?clamp(a.w/total,0.0,1.0):1.0;
 s.direct=V4(a.xyz,confidence);
 // Existing provider consumes albedo confidence; reject incomplete direct lighting
 // rather than applying confidence twice to already conservative irradiance.
 if(confidence<0.99999)s.albedo.w=0.0;
 dst[j]=s;
}
)S";
}
inline gfx::ComputeHandle createDdgiLightAccumulationPipeline(gfx::Device& d,bool publish){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiLightAccumulationSource(true,publish),g=ddgiLightAccumulationSource(false,publish);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI light accumulation";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiLightAccumulation(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle batch,gfx::BufferHandle accum,
 uint32_t first,uint32_t count,uint32_t batchFloat4Capacity,uint32_t accumFloat4Capacity,bool reset){
 if(!pipeline.valid()||!batch.valid()||!accum.valid()||batch.id==accum.id||!count||
 uint64_t(count)*2>batchFloat4Capacity||(uint64_t(first)+count)*2>accumFloat4Capacity||!d.gpuHealthy())return false;
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 d.setComputeBuffer(0,batch);d.setComputeBuffer(1,accum);
 uint32_t u[]={first,count,reset?1u:0u,0};d.setComputeUniforms(u,sizeof u);return d.dispatchChecked(count,1);
}
inline bool dispatchDdgiLightPublication(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle accum,gfx::BufferHandle source,gfx::BufferHandle dst,
 uint32_t first,uint32_t count,uint32_t accumFloat4Capacity,uint32_t surfaceCapacity){
 uint64_t endIndex=uint64_t(first)+count;
 if(!pipeline.valid()||!count||endIndex>surfaceCapacity||endIndex*2>accumFloat4Capacity||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={accum,source,dst};
 for(int i=0;i<3;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<3;++i)d.setComputeBuffer(i,h[i]);
 uint32_t u[]={first,count,0,0};d.setComputeUniforms(u,sizeof u);return d.dispatchChecked(count,1);
}
}
