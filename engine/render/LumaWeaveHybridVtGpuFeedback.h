#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridVirtualTexture.h"
#include "LumaWeaveHybridVtFeedback.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridVtGpuRequest {uint32_t key[4];float priority[4];};
static_assert(sizeof(HybridVtGpuRequest)==32);
inline constexpr char hybridVtFeedbackBody[]=R"S(
 if(i>=counts.x)return;
 Query q=queries[i];float weight=weights[i];
 Request r;r.key=uvec4(0u);r.priority=vec4(0.0);
 float mip=hybridTextureMip(q.uvWidthSlope.z,q.uvWidthSlope.w,q.distanceStretchGrazingExtent.x,q.distanceStretchGrazingExtent.y,q.distanceStretchGrazingExtent.z,q.distanceStretchGrazingExtent.w,q.mipBiasRange.x,0.0,float(counts.w-1u));
 if(q.validity.x==1u&&q.validity.y<layers&&mip>=0.0&&weight>0.0&&weight<=1e20&&abs(q.uvWidthSlope.x)<=1e8&&abs(q.uvWidthSlope.y)<=1e8){
 uint x=min(counts.y-1u,uint(clamp(q.uvWidthSlope.x,0.0,1.0)*float(counts.y)));
 uint y=min(counts.z-1u,uint(clamp(q.uvWidthSlope.y,0.0,1.0)*float(counts.z)));
 uint m=uint(floor(mip));r.key=uvec4(m,x>>m,y>>m,q.validity.y);r.priority.x=weight;
 requests[2u*i]=r;
 m=uint(ceil(mip));r.key=uvec4(m,x>>m,y>>m,q.validity.y);
 if(m==uint(floor(mip)))r.priority.x=0.0;
 requests[2u*i+1u]=r;
 }else{requests[2u*i]=r;requests[2u*i+1u]=r;}
)S";
inline std::string hybridVtFeedbackGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Query{vec4 uvWidthSlope,distanceStretchGrazingExtent,mipBiasRange;uvec4 validity;};
struct Request{uvec4 key;vec4 priority;};
layout(std430,binding=0) readonly buffer A{Query queries[];};
layout(std430,binding=1) readonly buffer B{float weights[];};
layout(std430,binding=2) writeonly buffer C{Request requests[];};
layout(std140,binding=8) uniform Params{uvec4 counts;uint layers;};
)S")+hybridTextureFootprintGLSL()+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridVtFeedbackBody+"}";
}
inline std::string hybridVtFeedbackMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Query{float4 uvWidthSlope,distanceStretchGrazingExtent,mipBiasRange;uint4 validity;};
struct Request{uint4 key;float4 priority;};
struct Params{uint4 counts;uint4 extra;};
)S"))+hybridTextureFootprintMetal()+AIVERSE_MSL_SOURCE(R"S(
kernel void vtFeedback(const device Query* queries [[buffer(0)]],const device float* weights [[buffer(1)]],device Request* requests [[buffer(2)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;uint layers=p.extra.x;
)S")+hybridVtFeedbackBody+"}";
}
struct alignas(16) HybridVtFeedbackParams{uint32_t counts[4],extra[4];};
inline gfx::ComputeHandle createHybridVtFeedback(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridVtFeedbackMetal(),g=hybridVtFeedbackGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid VT feedback";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridVtFeedback(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer queries,HybridLightingBuffer weights,HybridLightingBuffer requests,const HybridVtFeedbackParams& u,uint64_t budget){
 uint32_t n=u.counts[0];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>UINT32_MAX/2||n>budget/2||!u.counts[1]||u.counts[1]>(1u<<20)||!u.counts[2]||u.counts[2]>(1u<<20)||!u.counts[3]||u.counts[3]>30||!u.extra[0]||u.extra[0]>(1u<<16))return false;
 HybridLightingBuffer b[]={queries,weights,requests};uint64_t sizes[]={uint64_t(n)*64,uint64_t(n)*4,uint64_t(n)*64};
 for(unsigned i=0;i<3;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
// Fixed two records per ray, zero priority means invalid. No atomics.
// Host retains resource snapshot and filters resident/pending pages.
}
