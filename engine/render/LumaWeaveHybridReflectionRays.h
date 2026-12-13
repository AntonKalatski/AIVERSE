#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridReflectionMath.h"
#include "LumaWeaveHybridLightingDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridReflectionReceiver {
 float positionMax[4],normalRoughness[4],viewEpsilon[4],randomBias[4]; // xi.xy, origin bias z
};
struct alignas(16) HybridReflectionSample {float directionPdf[4];};
static_assert(sizeof(HybridReflectionReceiver)==64);
static_assert(sizeof(HybridReflectionSample)==16);
inline constexpr char hybridReflectionRayBody[]=R"S(
 if(i>=count)return;
 Receiver s=receivers[i];Ray r;r.originMax=vec4(0.0);r.directionEpsilon=vec4(0.0);
 vec3 d=vec3(0.0);float pdf=0.0;
 bool valid=s.positionMax.w>0.0&&s.positionMax.w<3.402823e38&&s.viewEpsilon.w>0.0&&
 s.viewEpsilon.w<s.positionMax.w&&s.randomBias.z>=0.0&&s.randomBias.z<s.positionMax.w;
 for(uint a=0u;a<3u;++a)if(!(abs(s.positionMax[a])<=1e6))valid=false;
 if(valid&&hybridSampleReflection(s.normalRoughness.xyz,s.viewEpsilon.xyz,s.normalRoughness.w,s.randomBias.xy,d,pdf)){
  r.originMax=vec4(s.positionMax.xyz+normalize(s.normalRoughness.xyz)*s.randomBias.z,s.positionMax.w);
  r.directionEpsilon=vec4(d,s.viewEpsilon.w);
 }else{d=vec3(0.0);pdf=0.0;}
 rays[i]=r;samples[i]=vec4(d,pdf);
)S";
inline std::string hybridReflectionRaysGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Receiver{vec4 positionMax,normalRoughness,viewEpsilon,randomBias;};
struct Ray{vec4 originMax,directionEpsilon;};
layout(std430,binding=0) readonly buffer Receivers{Receiver receivers[];};
layout(std430,binding=1) writeonly buffer Rays{Ray rays[];};
layout(std430,binding=2) writeonly buffer Samples{vec4 samples[];};
layout(std140,binding=8) uniform Params{uint count;uint p0,p1,p2;};
)S")+hybridReflectionGLSL()+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridReflectionRayBody+"}";
}
inline std::string hybridReflectionRaysMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Receiver{float4 positionMax,normalRoughness,viewEpsilon,randomBias;};
struct Ray{float4 originMax,directionEpsilon;};
)S"))+hybridReflectionMetal()+AIVERSE_MSL_SOURCE(R"S(
#define vec3 float3
#define vec4 float4
kernel void reflectionRays(const device Receiver* receivers [[buffer(0)]],device Ray* rays [[buffer(1)]],device float4* samples [[buffer(2)]],constant uint4& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.x;
)S")+hybridReflectionRayBody+"}";
}
inline gfx::ComputeHandle createHybridReflectionRays(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridReflectionRaysMetal(),g=hybridReflectionRaysGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="GGX reflection rays";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridReflectionRays(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer receivers,HybridLightingBuffer rays,HybridLightingBuffer samples,uint32_t count,uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>budget||
 !receivers.handle.valid()||!rays.handle.valid()||!samples.handle.valid()||
 receivers.handle.id==rays.handle.id||receivers.handle.id==samples.handle.id||rays.handle.id==samples.handle.id||
 count>receivers.bytes/sizeof(HybridReflectionReceiver)||count>rays.bytes/sizeof(SdfVolumeGpuRay)||count>samples.bytes/sizeof(HybridReflectionSample))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,receivers.handle);dev.setComputeBuffer(1,rays.handle);dev.setComputeBuffer(2,samples.handle);
 uint32_t u[4]={count,0,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Rejected samples have zero PDF and invalid ray. Host supplies regional
// receivers and random samples, orders dispatches and preserves zero contributions.
}
