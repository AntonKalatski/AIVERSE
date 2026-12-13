#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridLightingDispatch.h"
#include "LumaWeaveHybridTextureFootprint.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridTextureArrayQuery {
 float uvWidthSlope[4],distanceStretchGrazingExtent[4],mipBiasRange[4];
 uint32_t validity[4];
};
static_assert(sizeof(HybridTextureArrayQuery)==64);
inline constexpr char hybridTextureArraySampleBody[]=R"S(
 if(i>=count)return;
 Query q=queries[i];vec4 r=vec4(0.0);
 float mip=hybridTextureMip(q.uvWidthSlope.z,q.uvWidthSlope.w,q.distanceStretchGrazingExtent.x,q.distanceStretchGrazingExtent.y,q.distanceStretchGrazingExtent.z,q.distanceStretchGrazingExtent.w,q.mipBiasRange.x,q.mipBiasRange.y,q.mipBiasRange.z);
 if(q.validity.x==1u&&q.validity.y<layers&&mip>=0.0&&abs(q.uvWidthSlope.x)<=1e6&&abs(q.uvWidthSlope.y)<=1e6){
  r=SAMPLE(q.uvWidthSlope.xy,mip);
 }
 outputs[i]=r;
)S";
inline std::string hybridTextureArraySampleGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Query{vec4 uvWidthSlope,distanceStretchGrazingExtent,mipBiasRange;uvec4 validity;};
layout(binding=4) uniform sampler2DArray sourceTexture;
layout(std430,binding=12) readonly buffer A{Query queries[];};
layout(std430,binding=13) writeonly buffer B{vec4 outputs[];};
layout(std140,binding=16) uniform Params{uint count;uint layers,p1,p2;};
#define SAMPLE(uv,mip) textureLod(sourceTexture,vec3(uv,float(q.validity.y)),mip)
)S")+hybridTextureFootprintGLSL()+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridTextureArraySampleBody+"}";
}
inline std::string hybridTextureArraySampleMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
struct Query{float4 uvWidthSlope,distanceStretchGrazingExtent,mipBiasRange;uint4 validity;};
#define SAMPLE(uv,mip) sourceTexture.sample(s,uv,q.validity.y,level(mip))
)S"))+hybridTextureFootprintMetal()+AIVERSE_MSL_SOURCE(R"S(
kernel void sampleSurface(const device Query* queries [[buffer(0)]],device float4* outputs [[buffer(1)]],constant uint4& p [[buffer(8)]],texture2d_array<float> sourceTexture [[texture(0)]],uint i [[thread_position_in_grid]]){
 constexpr sampler s(coord::normalized,address::repeat,filter::linear,mip_filter::linear);
 uint count=p.x,layers=p.y;
)S")+hybridTextureArraySampleBody+"}";
}
inline gfx::ComputeHandle createHybridTextureArraySample(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridTextureArraySampleMetal(),g=hybridTextureArraySampleGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid array texture sample";d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;d.localSizeX=64;d.localSizeY=1;
 return dev.createCompute(d);
}
inline bool dispatchHybridTextureArraySample(gfx::Device& dev,gfx::ComputeHandle p,gfx::TextureHandle texture,HybridLightingBuffer queries,HybridLightingBuffer output,uint32_t count,uint32_t layers,uint64_t budget){
 if(!p.valid()||!texture.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||!layers||count>budget||!queries.handle.valid()||!output.handle.valid()||queries.handle.id==output.handle.id||count>queries.bytes/64||count>output.bytes/16)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeTexture(0,texture);dev.setComputeBuffer(0,queries.handle);dev.setComputeBuffer(1,output.handle);
 uint32_t u[4]={count,layers,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// One resident 2D array per batch; validity.y is layer index. Host certifies texture generation,
// mip interval, matching sampler repeat/linear policy and color space.
// Zero output on invalid query is not a valid material sample.
}
