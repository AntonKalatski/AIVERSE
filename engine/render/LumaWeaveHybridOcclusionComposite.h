#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoWeighted.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridOcclusionCompositeInput {
 float indirectDiffuse[4],directLight[4],existing[4],ao[4],contact[4];
 uint32_t validity[4]; // decomposition, AO, contact, reserved
};
struct alignas(16) HybridOcclusionCompositeOutput {float indirectDiffuse[4],directLight[4];};
static_assert(sizeof(HybridOcclusionCompositeInput)==96);
static_assert(sizeof(HybridOcclusionCompositeOutput)==32);
inline constexpr char hybridOcclusionCompositeBody[]=R"S(
 if(i>=count)return;
 Input s=inputs[i];Output r;r.indirectDiffuse=s.indirectDiffuse;r.directLight=s.directLight;
 if(s.validity.x==1u){
  // Inputs are unoccluded contributions. Existing factors are applied once.
  float a=s.existing.x,c=s.existing.y;
  if(!(a>=0.0&&a<=1.0&&c>=0.0&&c<=1.0)){outputs[i]=r;return;}
  if(s.validity.y==1u&&s.ao.x>=0.0&&s.ao.x<=1.0&&s.ao.y>=0.0&&s.ao.y<=1.0)
   a=mix(a,s.ao.x,s.ao.y*strength.x);
  if(s.validity.z==1u&&s.contact.x>=0.0&&s.contact.x<=1.0&&s.contact.y>=0.0&&s.contact.y<=1.0)
   c=mix(c,min(c,s.contact.x),s.contact.y*strength.y);
  r.indirectDiffuse.xyz*=a;r.directLight.xyz*=c;
 }
 outputs[i]=r;
)S";
inline std::string hybridOcclusionCompositeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Input{vec4 indirectDiffuse,directLight,existing,ao,contact;uvec4 validity;};
struct Output{vec4 indirectDiffuse,directLight;};
layout(std430,binding=0) readonly buffer A{Input inputs[];};
layout(std430,binding=1) writeonly buffer B{Output outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 strength;};
void main(){uint i=gl_GlobalInvocationID.x,count=counts.x;
)S")+hybridOcclusionCompositeBody+"}";
}
inline std::string hybridOcclusionCompositeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Input{float4 indirectDiffuse,directLight,existing,ao,contact;uint4 validity;};
struct Output{float4 indirectDiffuse,directLight;};
struct Params{uint4 counts;float4 strength;};
kernel void occlusionComposite(const device Input* inputs [[buffer(0)]],device Output* outputs [[buffer(1)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.counts.x;float4 strength=p.strength;
)S"))+hybridOcclusionCompositeBody+"}";
}
struct alignas(16) HybridOcclusionCompositeParams{uint32_t counts[4];float strength[4];};
inline gfx::ComputeHandle createHybridOcclusionComposite(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridOcclusionCompositeMetal(),g=hybridOcclusionCompositeGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid occlusion composite";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridOcclusionComposite(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,const HybridOcclusionCompositeParams& u,uint64_t budget){
 uint32_t n=u.counts[0];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>budget||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||n>in.bytes/96||n>out.bytes/32||!(u.strength[0]>=0&&u.strength[0]<=1&&u.strength[1]>=0&&u.strength[1]<=1))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
// Per-light direct contribution only; never multiply the whole HDR scene.
// min shadow fusion is a heuristic, not joint visibility integration.
// Host certifies unoccluded decomposition and preserves original lighting
// when decomposition is unavailable. Invalid decomposition output is passthrough.
}
