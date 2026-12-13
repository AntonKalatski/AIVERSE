#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfReduction.h"
namespace aiverse::render::hybrid {
inline constexpr char sdfAutoQuantizeBody[]=R"S(
 if(i>=(count+1u)/2u)return;
 float scale=FLOAT(metadata[0]);
 bool valid=metadata[2]==0u&&metadata[3]==count&&scale>0.0&&scale<=3.402823e38;
 uint packed=0u;
 for(uint k=0u;k<2u;++k){
  uint j=i*2u+k;if(j>=count)break;
  uint v=32768u;
  if(valid){
   float q=values[j]/scale;
   if(q>=0.0&&q<=32767.0)v=uint(floor(q));
  }
  packed|=v<<(16u*k);
 }
 words[i]=packed;
)S";
inline std::string sdfAutoQuantizeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{float values[];};
layout(std430,binding=1) writeonly buffer Output{uint words[];};
layout(std430,binding=2) readonly buffer Metadata{uint metadata[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
#define FLOAT(x) uintBitsToFloat(x)
void main(){uint i=gl_GlobalInvocationID.x,count=counts.x;
)S")+sdfAutoQuantizeBody+"}";
}
inline std::string sdfAutoQuantizeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Params{uint4 counts;float4 settings;};
#define FLOAT(x) as_type<float>(x)
kernel void autoQuantizeSdf(const device float* values [[buffer(0)]],device uint* words [[buffer(1)]],
 const device uint* metadata [[buffer(2)]],constant Params& u [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
 uint count=u.counts.x;
)S"))+sdfAutoQuantizeBody+"}";
}
inline gfx::ComputeHandle createSdfAutoQuantizePipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=sdfAutoQuantizeMetal(),g=sdfAutoQuantizeGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="SDF automatic quantization";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;
 return dev.createCompute(d);
}
// Caller orders reduction writes before this pass and preserves buffers until fence.
inline bool dispatchSdfAutoQuantize(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle values,uint64_t valueBytes,gfx::BufferHandle words,uint64_t wordBytes,
 gfx::BufferHandle metadata,uint64_t metadataBytes,uint32_t count){
 if(!p.valid()||!values.valid()||!words.valid()||!metadata.valid()||
 values.id==words.id||values.id==metadata.id||words.id==metadata.id||
 !count||count>42875||valueBytes<uint64_t(count)*4||
 wordBytes<uint64_t((count+1)/2)*4||metadataBytes<16||
 !dev.supportsCompute()||!dev.gpuHealthy())return false;
 SdfReductionParams u{};u.count=count;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,values);dev.setComputeBuffer(1,words);dev.setComputeBuffer(2,metadata);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked((count+1)/2);
}
}
