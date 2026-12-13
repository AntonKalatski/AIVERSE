#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridNativeEvidence.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridTraceEvidence {
 float interval[4]; // certified nearest distance bounds, unused
 uint32_t flags[4]; // known, occluded, nearest certified, conflict
};
static_assert(sizeof(HybridTraceEvidence)==32);
inline constexpr char hybridEvidenceFusionBody[]=R"S(
 if(i>=count)return;
 Evidence o;o.interval=vec4(0.0);o.flags=uvec4(0u);
 bool blocked=false,clear=false,nearest=false,conflict=false;
 float lo=0.0,hi=0.0;
 for(uint j=0u;j<4u;++j){
 Evidence e=inputs[i*4u+j];
 if(e.flags.w!=0u){conflict=true;continue;}
 if(e.flags.x!=1u||e.flags.y>1u)continue;
 if(e.flags.y==0u){clear=true;continue;}
 blocked=true;
 if(e.flags.z==1u&&e.interval.x>=0.0&&e.interval.y>=e.interval.x&&e.interval.y<=1e20){
 if(!nearest){lo=e.interval.x;hi=e.interval.y;nearest=true;}
 else{lo=max(lo,e.interval.x);hi=min(hi,e.interval.y);if(lo>hi)conflict=true;}
 }
 }
 if(conflict||(blocked&&clear))o.flags.w=1u;
 else if(blocked){o.flags=uvec4(1u,1u,nearest?1u:0u,0u);if(nearest)o.interval=vec4(lo,hi,0.0,0.0);}
 else if(clear)o.flags.x=1u;
 outputs[i]=o;
)S";
inline std::string hybridEvidenceFusionGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Evidence{vec4 interval;uvec4 flags;};
layout(std430,binding=0) readonly buffer A{Evidence inputs[];};
layout(std430,binding=1) writeonly buffer B{Evidence outputs[];};
layout(std140,binding=8) uniform Params{uint count;uint a,b,c;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridEvidenceFusionBody+"}";
}
inline std::string hybridEvidenceFusionMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Evidence{float4 interval;uint4 flags;};
kernel void fuseEvidence(const device Evidence* inputs [[buffer(0)]],device Evidence* outputs [[buffer(1)]],constant uint4& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.x;
)S"))+hybridEvidenceFusionBody+"}";
}
inline gfx::ComputeHandle createHybridEvidenceFusion(gfx::Device& dev){
 if(!dev.gpuHealthy()||!dev.supportsCompute()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto g=hybridEvidenceFusionGLSL(),m=hybridEvidenceFusionMetal();gfx::ComputeDesc d{};d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid evidence fusion";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridEvidenceFusion(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,uint32_t count,uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>UINT32_MAX/4||count>budget/4||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||count>in.bytes/128||count>out.bytes/32)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);uint32_t u[4]={count,0,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Four records per ray: screen, native, SDF, BVH. Missing sources zeroed.
// Host certifies identical ray, scene snapshot, material semantics and
// complete coverage for clear/nearest claims. Cache/environment are radiance
// sources, not geometry evidence. Conflict never becomes a certified miss.
}
