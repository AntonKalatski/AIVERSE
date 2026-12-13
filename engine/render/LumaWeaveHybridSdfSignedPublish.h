#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfGpuPublish.h"
namespace aiverse::render::hybrid {
// Destination is an inactive snapshot. Host reserves unique page and sample slots.
// Signed reservation = 4, signed resident = 5. Separate from unsigned flags 1/2.
inline constexpr uint32_t sdfSignedReserved=4,sdfSignedResident=5;
inline constexpr char sdfSignedPublishBody[]=R"S(
 if(i!=0u||a.x>=a.w||a.z==0u||a.z>42875u)return;
 uint base=a.x*8u;
 // Only publish into the reservation matching this job.
 if(pages[base]!=a.y||pages[base+1u]!=b.x||pages[base+2u]!=b.y||
 pages[base+6u]!=b.z||pages[base+7u]!=b.w||pages[base+3u]!=4u)return;
 uint n=(a.z+1u)/2u;
 if(c.x>c.y||n>c.y-c.x)return;
 float scale=FLOAT(metadata[0]),error=FLOAT(metadata[1]);
 if(metadata[2]!=0u||metadata[3]!=a.z||!(scale>0.0&&scale<=3.402823e38)||
 !(error>=0.0&&error<=3.402823e38)){pages[base+3u]=0u;return;}
 for(uint j=0u;j<n;++j){
  uint w=words[c.x+j];
  uint lo=w&65535u,hi=w>>16u;
  if((lo>32760u&&lo<32776u)||(j*2u+1u<a.z&&hi>32760u&&hi<32776u)){
   pages[base+3u]=0u;return;
  }
 }
 float bound=error+scale*2.0;
 if(!(bound>=error&&bound<=3.402823e38)){pages[base+3u]=0u;return;}
 pages[base+4u]=BITS(scale);pages[base+5u]=BITS(bound);
 pages[base+3u]=5u;
)S";
inline std::string sdfSignedPublishGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Words{uint words[];};
layout(std430,binding=1) readonly buffer Metadata{uint metadata[];};
layout(std430,binding=2) buffer Pages{uint pages[];};
layout(std140,binding=8) uniform Params{uvec4 a,b,c;};
#define FLOAT(x) uintBitsToFloat(x)
#define BITS(x) floatBitsToUint(x)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+sdfSignedPublishBody+"}";
}
inline std::string sdfSignedPublishMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Params{uint4 a,b,c;};
#define FLOAT(x) as_type<float>(x)
#define BITS(x) as_type<uint>(x)
kernel void publishSignedSdf(const device uint* words [[buffer(0)]],const device uint* metadata [[buffer(1)]],
 device uint* pages [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 a=u.a,b=u.b,c=u.c;
)S"))+sdfSignedPublishBody+"}";
}
inline gfx::ComputeHandle createSdfSignedPublishPipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=sdfSignedPublishMetal(),g=sdfSignedPublishGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Signed SDF page publication";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;
 return dev.createCompute(d);
}
inline bool dispatchSdfSignedPublish(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle words,uint64_t wordBytes,gfx::BufferHandle metadata,uint64_t metadataBytes,
 gfx::BufferHandle pages,uint64_t pageBytes,const SdfPublishParams& u){
 if(!p.valid()||!words.valid()||!metadata.valid()||!pages.valid()||
 words.id==metadata.id||words.id==pages.id||metadata.id==pages.id||
 !dev.supportsCompute()||!dev.gpuHealthy())return false;
 if(!u.count||u.count>42875||u.page>=u.pageCount||u.pageCount>UINT32_MAX/8||
 uint64_t(u.pageCount)*32>pageBytes||metadataBytes<16||
 uint64_t(u.wordCapacity)*4>wordBytes||!(u.generationLo||u.generationHi)||
 !(u.revisionLo||u.revisionHi))return false;
 uint64_t n=(u.count+1)/2;
 if(uint64_t(u.slot)*n!=u.wordOffset||uint64_t(u.wordOffset)+n>u.wordCapacity)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,words);dev.setComputeBuffer(1,metadata);dev.setComputeBuffer(2,pages);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(1);
}
}
