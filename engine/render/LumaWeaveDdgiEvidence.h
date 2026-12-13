#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiRays.h"
#include "../gfx/Gfx.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiGpuEvidence {uint32_t hits{},clear{},unknown{},state{};};
static_assert(sizeof(DdgiGpuEvidence)==16);
inline std::string ddgiEvidenceSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct U {uint4 batch;float4 params;};
kernel void ddgiEvidence(device const float4* hits [[buffer(0)]],
 device uint4* evidence [[buffer(1)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define OUT uint4
)S"):R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer Hits {vec4 hits[];};
layout(std430,binding=13) writeonly buffer Evidence {uvec4 evidence[];};
layout(std140,binding=16) uniform U {uvec4 batch;vec4 params;} u;
void main(){uint i=gl_GlobalInvocationID.x;
#define OUT uvec4
)S")+R"S(
 if(i>=u.batch.y)return;
 uint h=0u,c=0u,k=0u;
 for(uint j=0u;j<u.batch.z;++j){
  float status=hits[(i*u.batch.z+j)*2u].y;
  if(status==1.0)++h;else if(status==2.0)++c;else ++k;
 }
 uint state=float(h+c)/float(u.batch.z)>=u.params.x?1u:0u;
 evidence[u.batch.x+i]=OUT(h,c,k,state);
}
#undef OUT
)S";
}
inline gfx::ComputeHandle createDdgiEvidencePipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiEvidenceSource(true),g=ddgiEvidenceSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI evidence";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiEvidence(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle hits,
 gfx::BufferHandle evidence,DdgiUpdateBatch b,uint32_t hitCapacity,uint32_t evidenceCapacity,float coverage,uint64_t maxOps){
 uint64_t n=uint64_t(b.probes)*b.raysPerProbe;
 if(!pipeline.valid()||!hits.valid()||!evidence.valid()||hits.id==evidence.id||!n||
 n>hitCapacity||n>UINT32_MAX/2u||n>maxOps||uint64_t(b.first)+b.probes>evidenceCapacity||
 !std::isfinite(coverage)||coverage<=0||coverage>1||!d.gpuHealthy())return false;
 struct alignas(16) U {uint32_t batch[4];float params[4];};
 U u{{b.first,b.probes,b.raysPerProbe,0},{coverage,0,0,0}};
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 d.setComputeBuffer(0,hits);d.setComputeBuffer(1,evidence);d.setComputeUniforms(&u,sizeof u);
 return d.dispatchChecked(b.probes,1);
}
}
