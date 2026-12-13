#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiScroll.h"
#include "LumaWeaveDdgiIrradianceDispatch.h"
namespace aiverse::render::hybrid {
inline std::string ddgiScrollSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct U {uint4 extent,tile;};
kernel void ddgiScroll(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> src [[texture(4)]],device const uint* remap [[buffer(0)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define U2 uint2
#define V4 float4
#define LOAD(p) src.read(p)
#define STORE(p,v) dst.write(v,p)
)S"):R"S(#version 450
layout(local_size_x=64) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D src;
layout(std430,binding=12) readonly buffer Remap {uint remap[];};
layout(std140,binding=16) uniform U {uvec4 extent,tile;} u;
#define U2 uvec2
#define V4 vec4
#define LOAD(p) texelFetch(src,ivec2(p),0)
#define STORE(p,v) imageStore(dst,ivec2(p),v)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.extent.x*u.extent.y)return;
 U2 p=U2(i%u.extent.x,i/u.extent.x);
 uint stride=u.tile.x,cols=u.tile.y;
 uint probe=p.x/stride+(p.y/stride)*cols;
 V4 value=V4(0.0);
 if(probe<u.tile.z){
  uint old=remap[probe];
  if(old<u.tile.z){
   U2 q=U2(old%cols,old/cols)*stride+p%stride;
   value=LOAD(q);
  }
 }
 STORE(p,value);
}
#undef LOAD
#undef STORE
)S";
}
inline gfx::ComputeHandle createDdgiScrollPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiScrollSource(true),g=ddgiScrollSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI atlas scroll";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiScroll(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::TextureHandle src,
 gfx::TextureHandle dst,gfx::BufferHandle remap,const DdgiAtlasLayout& a,uint32_t remapCapacity,uint64_t maxTexels){
 if(!validDdgiAtlas(a)||!pipeline.valid()||!src.valid()||!dst.valid()||src.id==dst.id||
 !remap.valid()||remapCapacity<a.probes||!d.gpuHealthy())return false;
 uint64_t n=uint64_t(a.width)*a.height;if(n>maxTexels||n>UINT32_MAX)return false;
 uint32_t u[8]={a.width,a.height,0,0,a.stride,a.columns,a.probes,0};
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 if(!d.bindComputeStorageTexture(0,dst))return false;
 d.setComputeTexture(d.info().backend==gfx::Backend::Metal?4:0,src);
 d.setComputeBuffer(0,remap);d.setComputeUniforms(u,sizeof u);
 return d.dispatchChecked(uint32_t(n),1);
}
}
