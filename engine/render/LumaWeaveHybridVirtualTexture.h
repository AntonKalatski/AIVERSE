#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridTextureSample.h"
#include "../gfx/VirtualTextureSampling.h"
namespace aiverse::render::hybrid {
inline constexpr char hybridVirtualBody[]=R"S(
 if(i>=count)return;
 Query q=queries[i];vec4 r=vec4(0.0);
 float mip=hybridTextureMip(q.uvWidthSlope.z,q.uvWidthSlope.w,q.distanceStretchGrazingExtent.x,q.distanceStretchGrazingExtent.y,q.distanceStretchGrazingExtent.z,q.distanceStretchGrazingExtent.w,q.mipBiasRange.x,0.0,float(levels-1u));
 if(q.validity.x==1u&&q.validity.y<layers&&mip>=0.0){
  r=SAMPLE(q.uvWidthSlope.xy,q.validity.y,mip);
 }
 outputs[i]=r;
)S";
inline std::string hybridVirtualGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Query{vec4 uvWidthSlope,distanceStretchGrazingExtent,mipBiasRange;uvec4 validity;};
layout(binding=4) uniform sampler2DArray atlas;
layout(binding=5) uniform sampler2DArray table;
layout(std430,binding=12) readonly buffer A{Query queries[];};
layout(std430,binding=13) writeonly buffer B{vec4 outputs[];};
layout(std140,binding=16) uniform Params{uvec4 counts;vec4 settings;};
#define SAMPLE(uv,layer,mip) aiverseSampleVirtualTrilinear(atlas,table,uv,int(layer),settings.x,vec4(0.0),vec2(0.0),vec2(0.0),mip,int(levels),0,0)
)S")+gfx::kVirtualTextureGLSL+hybridTextureFootprintGLSL()+"\nvoid main(){uint i=gl_GlobalInvocationID.x,count=counts.x,layers=counts.y,levels=counts.z;\n"+hybridVirtualBody+"}";
}
inline std::string hybridVirtualMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
struct Query{float4 uvWidthSlope,distanceStretchGrazingExtent,mipBiasRange;uint4 validity;};
struct Params{uint4 counts;float4 settings;};
#define SAMPLE(uv,layer,mip) aiverse_sample_virtual_trilinear(atlas,table,s,uv,layer,p.settings.x,float4(0.0),float2(0.0),float2(0.0),mip,levels,0u,0u)
)S"))+gfx::kVirtualTextureMSL+hybridTextureFootprintMetal()+AIVERSE_MSL_SOURCE(R"S(
kernel void sampleVirtual(const device Query* queries [[buffer(0)]],device float4* outputs [[buffer(1)]],constant Params& p [[buffer(8)]],texture2d_array<float,access::sample> atlas [[texture(0)]],texture2d_array<float,access::read> table [[texture(1)]],uint i [[thread_position_in_grid]]){
 constexpr sampler s(coord::normalized,address::clamp_to_edge,filter::linear,mip_filter::linear);
 uint count=p.counts.x,layers=p.counts.y,levels=p.counts.z;
)S")+hybridVirtualBody+"}";
}
struct alignas(16) HybridVirtualParams{uint32_t counts[4];float settings[4];};
inline gfx::ComputeHandle createHybridVirtual(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridVirtualMetal(),g=hybridVirtualGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid indexed VT";d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridVirtual(gfx::Device& dev,gfx::ComputeHandle p,gfx::TextureHandle atlas,gfx::TextureHandle table,HybridLightingBuffer queries,HybridLightingBuffer output,const HybridVirtualParams& u,uint64_t budget){
 uint32_t n=u.counts[0],layers=u.counts[1],levels=u.counts[2];
 if(!p.valid()||!atlas.valid()||!table.valid()||atlas.id==table.id||!dev.gpuHealthy()||!dev.supportsCompute()||!n||!layers||!levels||levels>32||layers>2147483647u/levels||n>budget/2||!(u.settings[0]>=0&&u.settings[0]<=32768)||!queries.handle.valid()||!output.handle.valid()||queries.handle.id==output.handle.id||n>queries.bytes/64||n>output.bytes/16)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeTexture(0,atlas);dev.setComputeTexture(1,table);dev.setComputeBuffer(0,queries.handle);dev.setComputeBuffer(1,output.handle);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
// Indexed table only; host certifies matching atlas/table snapshot and extents.
// Clamp addressing, explicit virtual LOD, zero physical gradients (base page
// sampling). Zero fallback is not a residency certificate; feedback pending.
}
