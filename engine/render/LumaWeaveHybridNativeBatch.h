#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridTraceFrame.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridNativePackParams {uint32_t counts[4];float settings[4];};
// counts: rays, certified material records, complete coverage, reserved.
// settings.x: certified absolute distance error.
inline constexpr char hybridNativePackBody[]=R"S(
 if(i>=counts.x)return;
 Evidence e;e.interval=vec4(0.0);e.flags=uvec4(0u);
 for(uint j=0u;j<4u;++j)outputs[i*4u+j]=e;
 if(counts.y!=1u)return;
 Hit h=hits[i];Ray r=rays[i];
 float t=h.distanceBary.x;
 if(h.status.x==1u&&t>=r.directionEpsilon.w&&t<=r.originMax.w&&r.originMax.w>0.0&&r.originMax.w<=1e6){
 e.flags=uvec4(1u,1u,counts.z,0u);
 if(counts.z==1u)e.interval=vec4(max(0.0,t-settings.x),min(r.originMax.w,t+settings.x),0.0,0.0);
 }else if(h.status.x==2u&&counts.z==1u)e.flags.x=1u;
 outputs[i*4u+1u]=e;
)S";
inline std::string hybridNativePackGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Hit{vec4 distanceBary;uvec4 status;};struct Ray{vec4 originMax,directionEpsilon;};struct Evidence{vec4 interval;uvec4 flags;};
layout(std430,binding=0) readonly buffer A{Hit hits[];};
layout(std430,binding=1) readonly buffer B{Ray rays[];};
layout(std430,binding=2) writeonly buffer C{Evidence outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridNativePackBody+"}";
}
inline std::string hybridNativePackMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Hit{float4 distanceBary;uint4 status;};struct Ray{float4 originMax,directionEpsilon;};struct Evidence{float4 interval;uint4 flags;};
struct Params{uint4 counts;float4 settings;};
kernel void packNative(const device Hit* hits [[buffer(0)]],const device Ray* rays [[buffer(1)]],device Evidence* outputs [[buffer(2)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S"))+hybridNativePackBody+"}";
}
inline gfx::ComputeHandle createHybridNativePack(gfx::Device& dev){
 if(!dev.gpuHealthy()||!dev.supportsCompute()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto g=hybridNativePackGLSL(),m=hybridNativePackMetal();gfx::ComputeDesc d{};d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid native evidence packing";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridNativePack(gfx::Device& dev,gfx::ComputeHandle p,const HybridTraceFrameBuffers& b,const HybridNativePackParams& u,uint64_t budget){
 uint32_t n=u.counts[0];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>UINT32_MAX/4||n>budget/4||u.counts[1]>1||u.counts[2]>1||!(u.settings[0]>=0&&u.settings[0]<=1e6))return false;
 HybridLightingBuffer all[]={b.nativeHits,b.rays,b.evidence};uint64_t sizes[]={uint64_t(n)*32,uint64_t(n)*32,uint64_t(n)*128};
 for(unsigned i=0;i<3;++i){if(!all[i].handle.valid()||all[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(all[i].handle.id==all[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,all[i].handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
template<class Order>
bool encodeHybridNativeBatch(gfx::Device& dev,const RtFrameResources& scene,gfx::ComputeHandle query,gfx::ComputeHandle pack,gfx::ComputeHandle fuse,const HybridTraceFrameBuffers& b,const HybridNativePackParams& u,uint64_t budget,Order order){
 uint64_t n=u.counts[0];if(!n||n>budget/9||!query.valid()||!pack.valid()||!fuse.valid())return false;
 HybridLightingBuffer all[]={b.rays,b.nativeHits,b.evidence,b.fused};uint64_t sizes[]={n*32,n*32,n*128,n*32};
 for(unsigned i=0;i<4;++i){if(!all[i].handle.valid()||all[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(all[i].handle.id==all[j].handle.id)return false;}
 return dispatchHybridMaterialQuery(dev,query,scene,b.rays,b.nativeHits,uint32_t(n),n)&&order()&&dispatchHybridNativePack(dev,pack,b,u,n*4)&&order()&&dispatchHybridEvidenceFusion(dev,fuse,b.evidence,b.fused,uint32_t(n),n*4)&&order();
}
// Native-only batch. Complete coverage must include material semantics,
// excluded transmission policy, ray region and current scene snapshot.
// Default zero certification produces unknown, never false visibility.
}
