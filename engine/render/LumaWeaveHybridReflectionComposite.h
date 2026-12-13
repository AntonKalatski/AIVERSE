#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridLightingDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridReflectionCompositeInput {
 float scene[4],existingSpecular[4],hybridSpecular[4];
 uint32_t validity[4]; // certified decomposition, hybrid valid, reserved
};
static_assert(sizeof(HybridReflectionCompositeInput)==64);
inline constexpr char hybridReflectionCompositeBody[]=R"S(
 if(i>=count)return;
 Input s=inputs[i];vec4 r=s.scene;
 bool valid=s.validity.x==1u&&s.validity.y==1u&&s.hybridSpecular.w>0.0&&s.hybridSpecular.w<=1.0;
 for(uint k=0u;k<3u;++k){
  if(!(s.scene[k]>=0.0&&s.scene[k]<=1e20&&s.existingSpecular[k]>=0.0&&s.existingSpecular[k]<=s.scene[k]&&s.hybridSpecular[k]>=0.0&&s.hybridSpecular[k]<=1e20))valid=false;
 }
 if(valid){
  float w=s.hybridSpecular.w*strength;
  r.xyz=(s.scene.xyz-s.existingSpecular.xyz)+mix(s.existingSpecular.xyz,s.hybridSpecular.xyz,w);
 }
 outputs[i]=r;
)S";
inline std::string hybridReflectionCompositeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Input{vec4 scene,existingSpecular,hybridSpecular;uvec4 validity;};
layout(std430,binding=0) readonly buffer A{Input inputs[];};
layout(std430,binding=1) writeonly buffer B{vec4 outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x,count=counts.x;float strength=settings.x;
)S")+hybridReflectionCompositeBody+"}";
}
inline std::string hybridReflectionCompositeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
struct Input{float4 scene,existingSpecular,hybridSpecular;uint4 validity;};
struct Params{uint4 counts;float4 settings;};
kernel void reflectionComposite(const device Input* inputs [[buffer(0)]],device float4* outputs [[buffer(1)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.counts.x;float strength=p.settings.x;
)S"))+hybridReflectionCompositeBody+"}";
}
struct alignas(16) HybridReflectionCompositeParams{uint32_t counts[4];float settings[4];};
inline gfx::ComputeHandle createHybridReflectionComposite(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridReflectionCompositeMetal(),g=hybridReflectionCompositeGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid HDR specular replacement";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridReflectionComposite(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,const HybridReflectionCompositeParams& u,uint64_t budget){
 uint32_t n=u.counts[0];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>budget||!(u.settings[0]>=0&&u.settings[0]<=1)||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||n>in.bytes/64||n>out.bytes/16)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
// ExistingSpecular must be the exact replaceable indirect specular term
// already included in scene, not direct specular. All values share linear
// HDR exposure. Unknown decomposition preserves scene. Host packs inputs
// and publishes before tone mapping; no native PRISMA call site here.
}
