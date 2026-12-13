#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridLightingDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAoRange {uint32_t offset,count,reserved[2];};
struct alignas(16) HybridAoResult {float visibility,confidence,lower,upper;};
static_assert(sizeof(HybridAoResult)==16);
inline constexpr char hybridAoBody[]=R"S(
 if(i>=counts.x)return;
 uvec4 r=ranges[i];vec4 outValue=vec4(1.0,0.0,0.0,1.0);
 if(r.y>0u&&r.y<=counts.z&&r.x<=counts.y&&r.y<=counts.y-r.x){
 uint visible=0u,known=0u;
 for(uint j=0u;j<r.y;++j){
  Result s=resolved[r.x+j];
  if(s.visibility.x!=1u||s.visibility.w!=0u||s.visibility.y>1u)continue;
  ++known;if(s.visibility.y==0u)++visible;
 }
 float inv=1.0/float(r.y);
 outValue=vec4(known>0u?float(visible)/float(known):1.0,float(known)*inv,float(visible)*inv,float(visible+r.y-known)*inv);
 }
 outputs[i]=outValue;
)S";
inline std::string hybridAoGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Result{vec4 radiance;uvec4 visibility;};
layout(std430,binding=0) readonly buffer A{Result resolved[];};
layout(std430,binding=1) readonly buffer B{uvec4 ranges[];};
layout(std430,binding=2) writeonly buffer C{vec4 outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoBody+"}";
}
inline std::string hybridAoMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Result{float4 radiance;uint4 visibility;};
kernel void cs_main(const device Result* resolved [[buffer(0)]],const device uint4* ranges [[buffer(1)]],device float4* outputs [[buffer(2)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"))+hybridAoBody+"}";
}
inline gfx::ComputeHandle createHybridAo(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridAoMetal(),g=hybridAoGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid AO visibility";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridAo(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer resolved,HybridLightingBuffer ranges,HybridLightingBuffer output,const uint32_t (&counts)[4],uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!counts[0]||!counts[1]||!counts[2]||counts[2]>1024||counts[0]>budget/counts[2])return false;
 HybridLightingBuffer b[]={resolved,ranges,output};uint64_t sizes[]={uint64_t(counts[1])*sizeof(HybridLightingOutput),uint64_t(counts[0])*16,uint64_t(counts[0])*16};
 for(unsigned i=0;i<3;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(counts,sizeof counts);return dev.dispatchChecked(counts[0]);
}
// Equal-weight cosine-distributed hemisphere rays within AO radius.
// Bounds describe sampled visibility, not statistical confidence intervals.
// Unknown rays are not misses; host blends using coverage and supplies rays.
}
