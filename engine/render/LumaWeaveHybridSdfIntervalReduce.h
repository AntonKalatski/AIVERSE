#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfReduction.h"
namespace aiverse::render::hybrid {
// Convert intervals to upper endpoints and charge maximum interval width
// to the existing per-brick error. Unknown intervals remain invalid.
inline constexpr char sdfIntervalReduceBody[]=R"S(
 float m=0.0,w=0.0;uint bad=0u;
 for(uint j=lane;j<count;j+=64u){
  vec2 d=intervals[j];
  if(!(d.x>=0.0&&d.y>=d.x&&d.y<3.402823e38)){++bad;values[j]=-1.0;}
  else{values[j]=d.y;m=max(m,d.y);w=max(w,d.y-d.x);}
 }
 maxima[lane]=m;widths[lane]=w;invalid[lane]=bad;SYNC;
 for(uint stride=32u;stride>0u;stride/=2u){
  if(lane<stride){maxima[lane]=max(maxima[lane],maxima[lane+stride]);widths[lane]=max(widths[lane],widths[lane+stride]);invalid[lane]+=invalid[lane+stride];}
  SYNC;
 }
 if(lane==0u){
  float scale=max(maxima[0]/32760.0,1.17549435e-38);
  float e=widths[0]+error;
  metadata[0]=BITS(scale);metadata[1]=BITS(e);
  metadata[2]=invalid[0]+uint(!(e>=0.0&&e<3.402823e38));metadata[3]=count;
 }
)S";
inline std::string sdfIntervalReduceGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{vec2 intervals[];};
layout(std430,binding=1) writeonly buffer Values{float values[];};
layout(std430,binding=2) writeonly buffer Meta{uint metadata[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
shared float maxima[64],widths[64];shared uint invalid[64];
#define SYNC barrier()
#define BITS(x) floatBitsToUint(x)
void main(){uint lane=gl_LocalInvocationID.x,count=counts.x;float error=settings.x;
)S")+sdfIntervalReduceBody+"}";
}
inline std::string sdfIntervalReduceMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define SYNC threadgroup_barrier(mem_flags::mem_threadgroup)
#define BITS(x) as_type<uint>(x)
struct Params{uint4 counts;float4 settings;};
kernel void reduceIntervals(const device float2* intervals [[buffer(0)]],device float* values [[buffer(1)]],
 device uint* metadata [[buffer(2)]],constant Params& u [[buffer(8)]],uint lane [[thread_index_in_threadgroup]]){
 threadgroup float maxima[64],widths[64];threadgroup uint invalid[64];
 uint count=u.counts.x;float error=u.settings.x;
)S"))+sdfIntervalReduceBody+"}";
}
inline gfx::ComputeHandle createSdfIntervalReduction(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=sdfIntervalReduceMetal(),g=sdfIntervalReduceGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="SDF interval reduction";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;
 return dev.createCompute(d);
}
inline bool dispatchSdfIntervalReduction(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle intervals,uint64_t intervalBytes,gfx::BufferHandle values,uint64_t valueBytes,
 gfx::BufferHandle metadata,uint64_t metadataBytes,const SdfReductionParams& u){
 if(!p.valid()||!intervals.valid()||!values.valid()||!metadata.valid()||
 intervals.id==values.id||intervals.id==metadata.id||values.id==metadata.id||
 !u.count||u.count>42875||intervalBytes<uint64_t(u.count)*8||
 valueBytes<uint64_t(u.count)*4||metadataBytes<16||!std::isfinite(u.error)||u.error<0||
 !dev.supportsCompute()||!dev.gpuHealthy())return false;
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,intervals);dev.setComputeBuffer(1,values);dev.setComputeBuffer(2,metadata);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(64);
}
}
