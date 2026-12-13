#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiSampleDispatch.h"
namespace aiverse::render::hybrid {
// Material: linear base color RGB, metallic A.
// Weight: diffuse energy fraction RGB, valid A.
// Baseline: existing diffuse indirect contribution, already BRDF weighted.
// Output: signed HDR delta, confidence. Add once to scene, never as specular.
inline std::string ddgiPbrResolveSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V3 float3
#define V4 float4
kernel void ddgiPbr(device const float4* irradiance [[buffer(0)]],
 device const float4* material [[buffer(1)]],device const float4* weight [[buffer(2)]],
 device const float4* baseline [[buffer(3)]],texture2d<float,access::write> dst [[texture(0)]],
 constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define STORE(v) dst.write(v,uint2(i%u.x,i/u.x))
)S"):R"S(#version 450
#define V3 vec3
#define V4 vec4
layout(local_size_x=64) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(std430,binding=12) readonly buffer Irr {vec4 irradiance[];};
layout(std430,binding=13) readonly buffer Mat {vec4 material[];};
layout(std430,binding=14) readonly buffer Weight {vec4 weight[];};
layout(std430,binding=15) readonly buffer Baseline {vec4 baseline[];};
layout(std140,binding=16) uniform U {uvec4 u;};
#define STORE(v) imageStore(dst,ivec2(i%u.x,i/u.x),v)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.x*u.y)return;
 V4 e=irradiance[i],m=material[i],w=weight[i];
 V4 result=V4(0.0);
 if(w.w>0.0&&e.w>0.0){
  float c=clamp(e.w,0.0,1.0);
  V3 diffuse=max(e.xyz,V3(0.0))*clamp(m.xyz,V3(0.0),V3(1.0))*
   (1.0-clamp(m.w,0.0,1.0))*clamp(w.xyz,V3(0.0),V3(1.0))*0.318309886;
  V3 delta=(diffuse-baseline[i].xyz)*c;
  result=V4(clamp(delta,V3(-65504.0),V3(65504.0)),c);
 }
 STORE(result);
}
#undef STORE
)S";
}
inline gfx::ComputeHandle createDdgiPbrPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiPbrResolveSource(true),g=ddgiPbrResolveSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI diffuse PBR delta";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiPbr(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle irradiance,
 gfx::BufferHandle material,gfx::BufferHandle weight,gfx::BufferHandle baseline,gfx::TextureHandle dst,
 uint32_t width,uint32_t height,uint32_t capacity,bool baselineExact){
 uint64_t n=uint64_t(width)*height;
 if(!baselineExact||!pipeline.valid()||!dst.valid()||!n||n>capacity||n>UINT32_MAX||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={irradiance,material,weight,baseline};
 for(int i=0;i<4;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 if(!d.bindComputeStorageTexture(0,dst))return false;
 for(int i=0;i<4;++i)d.setComputeBuffer(i,h[i]);
 uint32_t u[4]={width,height,0,0};d.setComputeUniforms(u,sizeof u);
 return d.dispatchChecked(uint32_t(n),1);
}
}
