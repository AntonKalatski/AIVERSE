#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfGpuDispatch.h"
namespace aiverse::render::hybrid {
// Fixed host-selected scale; reduction reports maximum and invalid count.
// One word per pair avoids concurrent writes to packed INT16 samples.
struct alignas(16) SdfQuantizeParams {uint32_t count,mode,pad0,pad1;float scale,error,pad2,pad3;};
static_assert(sizeof(SdfQuantizeParams)==32);
inline constexpr char sdfQuantizeBody[]=R"S(
 if(mode==0u){
  if(i!=0u)return;
  float maximum=0.0;uint invalid=0u;
  for(uint j=0u;j<count;++j){
   float d=values[j];if(!(d>=0.0&&d<=3.402823e38))++invalid;
   else maximum=max(maximum,d);
  }
  words[0]=BITS(maximum);words[1]=invalid;return;
 }
 if(i>=(count+1u)/2u)return;
 uint packed=0u;
 for(uint k=0u;k<2u;++k){
  uint j=i*2u+k;if(j>=count)break;
  float d=values[j];float q=d/scale;
  uint v=(!(q>=0.0&&q<=32767.0))?32768u:uint(floor(q));
  packed|=v<<(16u*k);
 }
 words[i]=packed;
)S";
inline std::string sdfQuantizeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{float values[];};
layout(std430,binding=1) writeonly buffer Output{uint words[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
#define BITS(x) floatBitsToUint(x)
void main(){uint i=gl_GlobalInvocationID.x,count=counts.x,mode=counts.y;float scale=settings.x;
)S")+sdfQuantizeBody+"}";
}
inline std::string sdfQuantizeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Params{uint4 counts;float4 settings;};
#define BITS(x) as_type<uint>(x)
kernel void quantizeSdf(const device float* values [[buffer(0)]],device uint* words [[buffer(1)]],
 constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=u.counts.x,mode=u.counts.y;float scale=u.settings.x;
)S"))+sdfQuantizeBody+"}";
}
inline gfx::ComputeHandle createSdfQuantizePipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=sdfQuantizeMetal(),g=sdfQuantizeGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="SDF packed quantization";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=2;
 return dev.createCompute(d);
}
inline bool dispatchSdfQuantize(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle values,uint64_t valueBytes,gfx::BufferHandle words,uint64_t wordBytes,
 const SdfQuantizeParams& u){
 if(!p.valid()||!values.valid()||!words.valid()||values.id==words.id||
 !u.count||u.count>42875||u.mode>1||valueBytes<uint64_t(u.count)*4||
 !dev.supportsCompute()||!dev.gpuHealthy())return false;
 uint32_t n=u.mode==0?1:(u.count+1)/2;
 if(wordBytes<uint64_t(u.mode==0?2:n)*4)return false;
 if(u.mode==1&&(!(u.scale>0)||!std::isfinite(u.scale)||!std::isfinite(u.error)||u.error<0))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,values);dev.setComputeBuffer(1,words);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
}
