#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridNativeAoFrame.h"
inline constexpr char unusedHybridEvidenceConvertMarker[]="";
namespace aiverse::render::hybrid {
struct alignas(16) HybridEvidenceConvertParams{uint32_t counts[4];float settings[4];};
inline constexpr char hybridEvidenceConvertBody[]=R"S(
 if(i>=counts.x)return;
 Evidence e=inputs[i];Evidence a;a.interval=vec4(0.0);a.flags=uvec4(0u);
 if(e.flags.w!=0u)a.flags.w=1u;
 else if(e.flags.x==1u&&e.flags.y<=1u){
 a.flags.x=1u;a.flags.y=e.flags.y;
 if(e.flags.y==1u&&e.flags.z==1u&&e.interval.x>=0.0&&e.interval.y>=e.interval.x&&e.interval.y<=1e20&&e.interval.y-e.interval.x<=settings.x){
 a.interval.x=e.interval.x+(e.interval.y-e.interval.x)*0.5;
 a.flags.z=1u;
 }
 }
 outputs[i]=a;
)S";
inline std::string hybridEvidenceConvertGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Evidence{vec4 interval;uvec4 flags;};
layout(std430,binding=0) readonly buffer A{Evidence inputs[];};
layout(std430,binding=1) writeonly buffer B{Evidence outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridEvidenceConvertBody+"}";
}
inline std::string hybridEvidenceConvertMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Evidence{float4 interval;uint4 flags;};
struct Params{uint4 counts;float4 settings;};
kernel void cs_main(const device Evidence* inputs [[buffer(0)]],device Evidence* outputs [[buffer(1)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S"))+hybridEvidenceConvertBody+"}";
}
inline gfx::ComputeHandle createHybridEvidenceConvert(gfx::Device& dev){
 if(!dev.gpuHealthy()||!dev.supportsCompute()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto g=hybridEvidenceConvertGLSL(),m=hybridEvidenceConvertMetal();gfx::ComputeDesc d{};d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid AO evidence conversion";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridEvidenceConvert(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,uint32_t count,float maxWidth,uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>budget||!(maxWidth>=0&&maxWidth<=1e6)||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||count>in.bytes/32||count>out.bytes/32)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);
 HybridEvidenceConvertParams u{};u.counts[0]=count;u.settings[0]=maxWidth;dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(count);
}
template<class Order>
bool encodeHybridNativeAoGpu(gfx::Device& dev,HybridNativeRuntime& runtime,const RtFrameResources& scene,
 gfx::ComputeHandle generate,gfx::ComputeHandle convert,gfx::ComputeHandle resolve,
 HybridLightingBuffer receivers,HybridLightingBuffer ranges,HybridLightingBuffer evidence,HybridLightingBuffer output,
 uint32_t count,uint32_t samples,uint32_t frame,uint64_t completed,HybridNativePackParams params,float maxWidth,uint64_t budget,Order order){
 if(!convert.valid()||!(maxWidth>=0&&maxWidth<=1e6))return false;
 return encodeHybridNativeAoFrame(dev,runtime,scene,generate,resolve,receivers,ranges,evidence,output,count,samples,frame,completed,params,budget,
 [&](HybridLightingBuffer in,HybridLightingBuffer out,uint32_t n){return dispatchHybridEvidenceConvert(dev,convert,in,out,n,maxWidth,n);},order);
}
// Midpoint is a bounded approximation (error <= maxWidth/2), not exact distance.
// Caller chooses tolerance and retains runtime lease through submission.
}
