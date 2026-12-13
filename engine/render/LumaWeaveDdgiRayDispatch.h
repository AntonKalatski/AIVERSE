#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiRays.h"
#include "LumaWeaveSdfGpuDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiRayUniforms {
 uint32_t dims[4]{},batch[4]{}; // first, probes, rays per probe, frame
 float originSpacing[4]{};
};
static_assert(sizeof(DdgiRayUniforms)==48);
inline std::string ddgiRayKernel(bool metal){
 if(metal)return std::string("#include <metal_stdlib>\nusing namespace metal;\n")+ddgiRaySource(true)+AIVERSE_MSL_SOURCE(R"S(
struct U {uint4 dims,batch;float4 originSpacing;};
struct Probe {float4 offset;uint4 metadata;};
kernel void ddgiRays(device float4* rays [[buffer(0)]],device const Probe* probes [[buffer(1)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=u.batch.y*u.batch.z)return;
 uint p=u.batch.x+i/u.batch.z;
 rays[i*2u]=float4(ddgiProbePosition(p,u.dims.xyz,u.originSpacing.xyz,u.originSpacing.w,probes[p].offset.xyz),1);
 rays[i*2u+1u]=float4(ddgiDirection(i%u.batch.z,u.batch.z,p,u.batch.w),0);
}
)S");
 return std::string("#version 450\n")+ddgiRaySource(false)+R"S(
layout(local_size_x=64) in;
layout(std430,binding=12) writeonly buffer Rays {vec4 rays[];};
struct Probe {vec4 offset;uvec4 metadata;};
layout(std430,binding=13) readonly buffer Probes {Probe probes[];};
layout(std140,binding=16) uniform U {uvec4 dims,batch;vec4 originSpacing;} u;
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=u.batch.y*u.batch.z)return;
 uint p=u.batch.x+i/u.batch.z;
 rays[i*2u]=vec4(ddgiProbePosition(p,u.dims.xyz,u.originSpacing.xyz,u.originSpacing.w,probes[p].offset.xyz),1);
 rays[i*2u+1u]=vec4(ddgiDirection(i%u.batch.z,u.batch.z,p,u.batch.w),0);
}
)S";
}
inline gfx::ComputeHandle createDdgiRayPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiRayKernel(true),g=ddgiRayKernel(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI probe rays";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiRays(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle rays,
 const DdgiVolume& volume,DdgiUpdateBatch batch,uint32_t frame,uint32_t capacity,gfx::BufferHandle metadata,uint32_t metadataCapacity){
 uint64_t n=uint64_t(batch.probes)*batch.raysPerProbe;
 if(!metadata.valid()||metadata.id==rays.id||metadataCapacity<volume.size()||!pipeline.valid()||!rays.valid()||!n||n>capacity||n>UINT32_MAX/2u||
 uint64_t(batch.first)+batch.probes>volume.size()||!d.gpuHealthy())return false;
 DdgiRayUniforms u{};auto& v=volume.desc();
 for(int i=0;i<3;++i){u.dims[i]=v.dimensions[i];u.originSpacing[i]=float(v.origin[i]);if(!std::isfinite(u.originSpacing[i]))return false;}
 u.originSpacing[3]=float(v.spacing);if(!std::isfinite(u.originSpacing[3])||u.originSpacing[3]<=0)return false;
 u.batch[0]=batch.first;u.batch[1]=batch.probes;u.batch[2]=batch.raysPerProbe;u.batch[3]=frame;
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 d.setComputeBuffer(0,rays);d.setComputeBuffer(1,metadata);d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(uint32_t(n),1);
}
}
