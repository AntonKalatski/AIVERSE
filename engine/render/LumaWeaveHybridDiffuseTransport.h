#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridProbeFeedback.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridDiffuseSurface {
 float baseMetal[4],emission[4],directIrradiance[4],previousIrradiance[4];
 uint32_t validity[4]; // certified surface, direct valid, previous valid, reserved
};
static_assert(sizeof(HybridDiffuseSurface)==80);
inline constexpr char hybridDiffuseTransportBody[]=R"S(
 if(i>=count)return;
 Surface s=surfaces[i];vec4 result=vec4(0.0);
 if(s.validity.x==1u&&s.validity.y==1u&&validRadiance(s.directIrradiance)&&
 s.baseMetal.x>=0.0&&s.baseMetal.x<=1.0&&s.baseMetal.y>=0.0&&s.baseMetal.y<=1.0&&
 s.baseMetal.z>=0.0&&s.baseMetal.z<=1.0&&s.baseMetal.w>=0.0&&s.baseMetal.w<=1.0&&
 s.emission.x>=0.0&&s.emission.y>=0.0&&s.emission.z>=0.0&&
 s.emission.x<=cap&&s.emission.y<=cap&&s.emission.z<=cap){
 vec3 reflectance=s.baseMetal.xyz*(1.0-s.baseMetal.w);
 vec3 irradiance=min(s.directIrradiance.xyz,vec3(cap));
 if(s.validity.z==1u&&validRadiance(s.previousIrradiance)){
  irradiance+=min(s.previousIrradiance.xyz,vec3(cap))*gain;
 }
 vec3 radiance=min(s.emission.xyz+reflectance*(irradiance*0.31830988618),vec3(cap));
 result=vec4(radiance,s.directIrradiance.w);
 }
 outputRadiance[i]=result;
)S";
inline constexpr char hybridDiffuseValidity[]=R"S(
bool validRadiance(vec4 r){
 return r.x>=0.0&&r.y>=0.0&&r.z>=0.0&&r.x<3.402823e38&&r.y<3.402823e38&&r.z<3.402823e38&&r.w>0.0&&r.w<=1.0;
}
)S";
inline std::string hybridDiffuseTransportGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Surface{vec4 baseMetal,emission,directIrradiance,previousIrradiance;uvec4 validity;};
layout(std430,binding=0) readonly buffer Inputs{Surface surfaces[];};
layout(std430,binding=1) writeonly buffer Outputs{vec4 outputRadiance[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
)S")+hybridDiffuseValidity+"\nvoid main(){uint i=gl_GlobalInvocationID.x,count=counts.x;float gain=settings.x,cap=settings.y;\n"+hybridDiffuseTransportBody+"}";
}
inline std::string hybridDiffuseTransportMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
struct Surface{float4 baseMetal,emission,directIrradiance,previousIrradiance;uint4 validity;};
struct Params{uint4 counts;float4 settings;};
)S"))+hybridDiffuseValidity+AIVERSE_MSL_SOURCE(R"S(
kernel void diffuseTransport(const device Surface* surfaces [[buffer(0)]],device float4* outputRadiance [[buffer(1)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.counts.x;float gain=p.settings.x,cap=p.settings.y;
)S")+hybridDiffuseTransportBody+"}";
}
struct alignas(16) HybridDiffuseParams{uint32_t counts[4];float settings[4];};
inline gfx::ComputeHandle createHybridDiffuseTransport(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridDiffuseTransportMetal(),g=hybridDiffuseTransportGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="GI diffuse transport";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridDiffuseTransport(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,const HybridDiffuseParams& u,uint64_t budget){
 uint64_t n=u.counts[0];float gain=u.settings[0],cap=u.settings[1];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||
 !n||n>budget||n>in.bytes/sizeof(HybridDiffuseSurface)||n>out.bytes/16||
 !(gain>=0&&gain<1)||!(cap>0&&cap<=1e20f))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
// Inputs are irradiance (not directional radiance), linear HDR and previous
// immutable bounce snapshot. Host must supply certified surface/material,
// visibility and irradiance integration; gain/cap are stability controls,
// not proof of convergence for arbitrary host estimators.
}
