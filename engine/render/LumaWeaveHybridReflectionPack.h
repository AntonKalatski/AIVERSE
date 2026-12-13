#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridReflectionFrame.h"
namespace aiverse::render::hybrid {
inline constexpr char hybridReflectionPackBody[]=R"S(
 if(i>=count)return;
 Receiver s=receivers[i];Result r=resolved[i];Input o;
 o.normalRoughness=s.normalRoughness;o.view=s.viewEpsilon;
 o.baseMetal=baseMetal[i];o.directionPdf=samples[i];o.radiance=vec4(0.0);
 if(r.visibility.x==1u&&r.visibility.w==0u)o.radiance=r.radiance;
 outputs[i]=o;
)S";
inline std::string hybridReflectionPackGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Receiver{vec4 positionMax,normalRoughness,viewEpsilon,randomBias;};
struct Result{vec4 radiance;uvec4 visibility;};
struct Input{vec4 normalRoughness,view,baseMetal,directionPdf,radiance;};
layout(std430,binding=0) readonly buffer A{Receiver receivers[];};
layout(std430,binding=1) readonly buffer B{Result resolved[];};
layout(std430,binding=2) readonly buffer C{vec4 baseMetal[];};
layout(std430,binding=3) readonly buffer D{vec4 samples[];};
layout(std430,binding=4) writeonly buffer E{Input outputs[];};
layout(std140,binding=8) uniform Params{uint count;uint p0,p1,p2;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridReflectionPackBody+"}";
}
inline std::string hybridReflectionPackMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
struct Receiver{float4 positionMax,normalRoughness,viewEpsilon,randomBias;};
struct Result{float4 radiance;uint4 visibility;};
struct Input{float4 normalRoughness,view,baseMetal,directionPdf,radiance;};
kernel void reflectionPack(const device Receiver* receivers [[buffer(0)]],const device Result* resolved [[buffer(1)]],const device float4* baseMetal [[buffer(2)]],const device float4* samples [[buffer(3)]],device Input* outputs [[buffer(4)]],constant uint4& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.x;
)S"))+hybridReflectionPackBody+"}";
}
inline gfx::ComputeHandle createHybridReflectionPack(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridReflectionPackMetal(),g=hybridReflectionPackGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Reflection input packing";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridReflectionPack(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer receivers,HybridLightingBuffer resolved,HybridLightingBuffer materials,HybridLightingBuffer samples,HybridLightingBuffer output,uint32_t count,uint64_t budget){
 HybridLightingBuffer b[]={receivers,resolved,materials,samples,output};
 const size_t stride[]={sizeof(HybridReflectionReceiver),sizeof(HybridLightingOutput),16,sizeof(HybridReflectionSample),sizeof(HybridReflectionResolveInput)};
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>budget)return false;
 for(unsigned i=0;i<5;++i){if(!b[i].handle.valid()||count>b[i].bytes/stride[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<5;++i)dev.setComputeBuffer(i,b[i].handle);
 uint32_t u[4]={count,0,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
template<class Order>
bool encodeHybridReflectionLighting(gfx::Device& dev,gfx::ComputeHandle evidence,gfx::ComputeHandle lighting,gfx::ComputeHandle pack,
 const HybridReflectionFrameBuffers& b,HybridLightingBuffer hits,HybridLightingBuffer sdf,HybridLightingBuffer incident,HybridLightingBuffer resolved,HybridLightingBuffer materials,uint32_t count,uint64_t budget,Order order){
 if(!count||count>budget/3)return false;
 HybridLightingBuffer all[]={b.receivers,b.rays,b.samples,b.resolveInputs,b.output,hits,sdf,incident,resolved,materials};
 for(unsigned i=0;i<10;++i){if(!all[i].handle.valid())return false;for(unsigned j=0;j<i;++j)if(all[i].handle.id==all[j].handle.id)return false;}
 return dispatchHybridLightingResolve(dev,evidence,true,hits,{},sdf,count,count)&&order()&&
 dispatchHybridLightingResolve(dev,lighting,false,incident,sdf,resolved,count,count)&&order()&&
 dispatchHybridReflectionPack(dev,pack,b.receivers,resolved,materials,b.samples,b.resolveInputs,count,count)&&order();
}
// Host supplies matching SDF hits and incident screen/cache/environment
// radiance, receiver material values, real barriers and resource leases.
}
