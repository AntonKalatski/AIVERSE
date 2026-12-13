#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfReduction.h"
namespace aiverse::render::hybrid {
// One workgroup per brick. Each lane owns complete packed words.
// Metadata: scale, conservative error, invalid count, sample count.
inline constexpr char sdfSignedGpuQuantizeBody[]=R"S(
 float m=0.0,e=0.0;uint bad=0u;
 for(uint j=lane;j<count;j+=64u){
  vec2 v=intervals[j];
  if(!(v.x<=v.y&&abs(v.x)<3.402823e38&&abs(v.y)<3.402823e38)){++bad;continue;}
  m=max(m,max(abs(v.x),abs(v.y)));
  e=max(e,abs(v.y*0.5-v.x*0.5));
 }
 maxima[lane]=m;errors[lane]=e;invalid[lane]=bad;SYNC;
 for(uint stride=32u;stride>0u;stride/=2u){
  if(lane<stride){
   maxima[lane]=max(maxima[lane],maxima[lane+stride]);
   errors[lane]=max(errors[lane],errors[lane+stride]);
   invalid[lane]+=invalid[lane+stride];
  }SYNC;
 }
 float scale=max(maxima[0]/32760.0,1.17549435e-38);
 float bound=errors[0]+2.0*scale+extraError;
 bool valid=bound>=0.0&&bound<3.402823e38;
 for(uint k=lane;k<(count+1u)/2u;k+=64u){
  uint word=0u;
  for(uint h=0u;h<2u;++h){
   uint j=k*2u+h,bits=0x8000u;
   if(valid&&j<count){
    vec2 v=intervals[j];
    if(v.x<=v.y&&abs(v.x)<3.402823e38&&abs(v.y)<3.402823e38){
     float mid=v.x*0.5+v.y*0.5;
     int q=int(clamp(round(mid/scale),-32760.0,32760.0));
     bits=uint(q)&0xffffu;
    }
   }
   word|=bits<<(h*16u);
  }
  packed[k]=word;
 }
 if(lane==0u){
  metadata[0]=BITS(scale);metadata[1]=BITS(bound);
  metadata[2]=valid?invalid[0]:count;metadata[3]=count;
 }
)S";
inline std::string sdfSignedGpuQuantizeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{vec2 intervals[];};
layout(std430,binding=1) writeonly buffer Packed{uint packed[];};
layout(std430,binding=2) writeonly buffer Meta{uint metadata[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
shared float maxima[64],errors[64];shared uint invalid[64];
#define SYNC barrier()
#define BITS(x) floatBitsToUint(x)
void main(){uint lane=gl_LocalInvocationID.x,count=counts.x;float extraError=settings.x;
)S")+sdfSignedGpuQuantizeBody+"}";
}
inline std::string sdfSignedGpuQuantizeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define SYNC threadgroup_barrier(mem_flags::mem_threadgroup)
#define BITS(x) as_type<uint>(x)
struct Params{uint4 counts;float4 settings;};
kernel void quantizeSigned(const device float2* intervals [[buffer(0)]],device uint* packed [[buffer(1)]],device uint* metadata [[buffer(2)]],constant Params& u [[buffer(8)]],uint lane [[thread_index_in_threadgroup]]){
 threadgroup float maxima[64],errors[64];threadgroup uint invalid[64];
 uint count=u.counts.x;float extraError=u.settings.x;
)S"))+sdfSignedGpuQuantizeBody+"}";
}
inline gfx::ComputeHandle createSdfSignedGpuQuantize(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=sdfSignedGpuQuantizeMetal(),g=sdfSignedGpuQuantizeGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Signed SDF quantization";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;
 return dev.createCompute(d);
}
inline bool dispatchSdfSignedGpuQuantize(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle intervals,uint64_t intervalBytes,gfx::BufferHandle packed,uint64_t packedBytes,
 gfx::BufferHandle metadata,uint64_t metadataBytes,const SdfReductionParams& u){
 uint64_t n=u.count;
 if(!p.valid()||!dev.supportsCompute()||!dev.gpuHealthy()||!intervals.valid()||!packed.valid()||!metadata.valid()||
 intervals.id==packed.id||intervals.id==metadata.id||packed.id==metadata.id||
 !n||n>42875||n>intervalBytes/8||(n+1)/2>packedBytes/4||metadataBytes<16||
 !std::isfinite(u.error)||u.error<0)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,intervals);dev.setComputeBuffer(1,packed);dev.setComputeBuffer(2,metadata);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(64);
}
// Caller certifies extraError for FP32 arithmetic, interval reduction,
// interpolation and decoding. Signed metadata must not enter unsigned pages.
}
