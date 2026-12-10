#pragma once
#include "LumaWeaveHybridAoGpuBuild.h"
#include <array>

namespace aiverse::render::hybrid {
// Global conjunction over EVERY staged triangle. No atomics, no CPU
// readback, no uninitialized flags. Each invocation reduces up to 128
// words; distinct fenced buffers ping-pong until exactly one word remains.
inline constexpr uint32_t kHybridAoNativeValidityFanIn=128;
struct HybridAoNativeValidityLayout {
 uint32_t triangles{},aWords{},bWords{};
 uint64_t work{};
 bool valid()const{return triangles&&work;}
 uint64_t bytes()const{return 4ull*(uint64_t(aWords)+bWords+1);}
};
inline HybridAoNativeValidityLayout hybridAoNativeValidityLayout(uint32_t count){
 if(!count||count>4000000)return {};
 HybridAoNativeValidityLayout r{};r.triangles=count;
 unsigned pass=0;
 for(uint32_t n=count;;){
  const uint32_t next=(n+kHybridAoNativeValidityFanIn-1)/kHybridAoNativeValidityFanIn;
  r.work+=uint64_t(n)+next;
  if(next==1)break;
  if((pass++&1u)==0)r.aWords=std::max(r.aWords,next);
  else r.bWords=std::max(r.bWords,next);
  n=next;
 }
 return r;
}
struct HybridAoNativeValidityBuffers {HybridLightingBuffer a{},b{},global{};};
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativeValidityReduceBody[] = "";
#else
inline constexpr char hybridAoNativeValidityReduceBody[]=R"S(
 if(i>=counts.y)return;
 uint first=i*128u,end=first+min(128u,counts.x-first),ok=1u;
 for(uint j=first;j<end;++j)if(inputWords[j]!=1u)ok=0u;
 outputWords[i]=ok;
)S";
#endif
static_assert(kHybridAoNativeValidityFanIn==128);
inline std::string hybridAoNativeValidityGLSL(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer A{uint inputWords[];};
layout(std430,binding=1) writeonly buffer B{uint outputWords[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoNativeValidityReduceBody+"}";
#endif
}
inline std::string hybridAoNativeValidityMetal(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#include <metal_stdlib>
using namespace metal;
kernel void cs_main(const device uint* inputWords [[buffer(0)]],device uint* outputWords [[buffer(1)]],
 constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S")+hybridAoNativeValidityReduceBody+"}";
#endif
}
inline gfx::ComputeHandle createHybridAoNativeValidityReduce(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 if(!hybridAoComputeBackend(d,2))return {};
 auto g=hybridAoNativeValidityGLSL(),m=hybridAoNativeValidityMetal();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();
 desc.label="Native AO global staged triangle validity";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;
 return createHybridAoPortableCompute(d,desc,3u);
#endif
}
inline bool hybridAoNativeCheckBuffer(gfx::Device& d,HybridLightingBuffer b,uint64_t need){
 gfx::BufferInfo info{};
 return need&&b.handle.valid()&&need<=b.bytes&&d.bufferInfo(b.handle,info)&&need<=info.logicalBytes;
}
inline bool encodeHybridAoNativeValidityReduce(gfx::Device& d,gfx::ComputeHandle pipeline,
 HybridLightingBuffer perTriangle,const HybridAoNativeValidityBuffers& scratch,uint32_t triangles,uint64_t workBudget){
 const auto layout=hybridAoNativeValidityLayout(triangles);
 const uint64_t fence=d.gpuSubmissionFence();
 if(!pipeline.valid()||!layout.valid()||layout.work>workBudget||!fence||fence<=d.gpuCompletedFence()||
    !hybridAoComputeBackend(d,2))return false;
 const HybridLightingBuffer all[]={perTriangle,scratch.a,scratch.b,scratch.global};
 const uint64_t sizes[]={uint64_t(triangles)*4,uint64_t(layout.aWords)*4,uint64_t(layout.bWords)*4,4};
 for(unsigned i=0;i<4;++i){
  if(!sizes[i]){if(all[i].handle.valid()||all[i].bytes)return false;continue;}
  if(!hybridAoNativeCheckBuffer(d,all[i],sizes[i]))return false;
  for(unsigned j=0;j<i;++j)if(all[j].handle.valid()&&all[i].handle.id==all[j].handle.id)return false;
 }
 auto input=perTriangle;
 unsigned pass=0;
 for(uint32_t count=triangles;;){
  const uint32_t next=(count+127u)/128u;
  const auto out=next==1?scratch.global:((pass&1u)?scratch.b:scratch.a);
  if(!d.beginCompute(pipeline))return false;
  bool encoded=false;
  {
   struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
   d.setComputeBuffer(0,input.handle);d.setComputeBuffer(1,out.handle);
   const uint32_t u[]={count,next,0,0};d.setComputeUniforms(u,sizeof u);
   encoded=d.dispatchChecked(next);
  }
  if(!encoded||!d.gpuHealthy()||d.gpuSubmissionFence()!=fence)return false;
  if(next==1)return true;
  input=out;count=next;++pass;
 }
}
}
