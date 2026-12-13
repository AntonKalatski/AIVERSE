#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfQuantize.h"
namespace aiverse::render::hybrid {
// One 64-lane group per brick; each lane processes a strided subset.
struct alignas(16) SdfReductionParams {uint32_t count,pad0,pad1,pad2;float error,pad3,pad4,pad5;};
static_assert(sizeof(SdfReductionParams)==32);
inline constexpr char sdfReductionBody[]=R"S(
 float m=0.0;uint bad=0u;
 for(uint j=lane;j<count;j+=64u){
  float d=values[j];
  if(!(d>=0.0&&d<=3.402823e38))++bad;else m=max(m,d);
 }
 maxima[lane]=m;invalid[lane]=bad;SYNC;
 for(uint stride=32u;stride>0u;stride/=2u){
  if(lane<stride){maxima[lane]=max(maxima[lane],maxima[lane+stride]);invalid[lane]+=invalid[lane+stride];}
  SYNC;
 }
 if(lane==0u){
  float scale=max(maxima[0]/32760.0,1.17549435e-38);
  metadata[0]=BITS(scale);metadata[1]=BITS(error);
  metadata[2]=invalid[0];metadata[3]=count;
 }
)S";
inline std::string sdfReductionGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{float values[];};
layout(std430,binding=1) writeonly buffer Output{uint metadata[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
shared float maxima[64];shared uint invalid[64];
#define SYNC barrier()
#define BITS(x) floatBitsToUint(x)
void main(){uint lane=gl_LocalInvocationID.x,count=counts.x;float error=settings.x;
)S")+sdfReductionBody+"}";
}
inline std::string sdfReductionMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Params{uint4 counts;float4 settings;};
#define SYNC threadgroup_barrier(mem_flags::mem_threadgroup)
#define BITS(x) as_type<uint>(x)
kernel void reduceSdf(const device float* values [[buffer(0)]],device uint* metadata [[buffer(1)]],
 constant Params& u [[buffer(8)]],uint lane [[thread_index_in_threadgroup]]){
 threadgroup float maxima[64];threadgroup uint invalid[64];
 uint count=u.counts.x;float error=u.settings.x;
)S"))+sdfReductionBody+"}";
}
inline gfx::ComputeHandle createSdfReductionPipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=sdfReductionMetal(),g=sdfReductionGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="SDF parallel reduction";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;
 return dev.createCompute(d);
}
inline bool dispatchSdfReduction(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle values,uint64_t valueBytes,gfx::BufferHandle metadata,uint64_t metadataBytes,
 const SdfReductionParams& u){
 if(!p.valid()||!values.valid()||!metadata.valid()||values.id==metadata.id||
 !u.count||u.count>42875||valueBytes<uint64_t(u.count)*4||metadataBytes<16||
 !std::isfinite(u.error)||u.error<0||!dev.supportsCompute()||!dev.gpuHealthy())return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,values);dev.setComputeBuffer(1,metadata);dev.setComputeUniforms(&u,sizeof u);
 return dev.dispatchChecked(64);
}
}
