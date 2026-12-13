#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridDepthScratch.h"
#include "../gfx/Gfx.h"
namespace aiverse::render::hybrid {
// mode 0: normalize original depth; 1: reduce original depth;
// 2: reduce normalized scratch; 3: copy normalized scratch.
inline constexpr char streamingDepthGLSL[]=R"S(#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rg32f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D src;
layout(std140,binding=16) uniform Params {uvec4 extent;uvec4 control;};
void main(){
 uvec2 p=gl_GlobalInvocationID.xy;
 if(any(greaterThanEqual(p,extent.zw)))return;
 vec2 r=vec2(1,0);
 uint mode=control.z;
 uint n=(mode==1u||mode==2u)?2u:1u;
 for(uint y=0;y<n;++y)for(uint x=0;x<n;++x){
  uvec2 q=p*n+uvec2(x,y);
  if(any(greaterThanEqual(q,extent.xy)))continue;
  vec2 d=texelFetch(src,ivec2(q),0).rg;
  if(mode<2u){float z=control.w!=0u?1.0-d.x:d.x;d=vec2(z);}
  r=vec2(min(r.x,d.x),max(r.y,d.y));
 }
 imageStore(dst,ivec2(p+control.xy),vec4(r,0,0));
}
)S";
inline constexpr char streamingDepthMetal[]=AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct Params{uint4 extent;uint4 control;};
kernel void streamingDepth(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> src [[texture(4)]],
 constant Params& u [[buffer(8)]],uint2 p [[thread_position_in_grid]]){
 if(any(p>=u.extent.zw))return;
 float2 r=float2(1,0);
 uint mode=u.control.z;
 uint n=(mode==1u||mode==2u)?2u:1u;
 for(uint y=0;y<n;++y)for(uint x=0;x<n;++x){
  uint2 q=p*n+uint2(x,y);
  if(any(q>=u.extent.xy))continue;
  float2 d=src.read(q).rg;
  if(mode<2u){float z=u.control.w!=0u?1.0f-d.x:d.x;d=float2(z);}
  r=float2(min(r.x,d.x),max(r.y,d.y));
 }
 dst.write(float4(r,0,0),p+u.control.xy);
}
)S");
inline gfx::ComputeHandle createStreamingDepthPipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 gfx::ComputeDesc d{};d.msl=streamingDepthMetal;d.glsl=streamingDepthGLSL;
 d.label="Hybrid streaming depth";d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;
 return dev.createCompute(d);
}
inline bool dispatchStreamingDepth(gfx::Device& dev,gfx::ComputeHandle pipeline,
 gfx::TextureHandle src,gfx::TextureHandle dst,uint32_t sw,uint32_t sh,
 uint32_t dw,uint32_t dh,uint32_t x,uint32_t y,uint32_t mode,bool reversed){
 if(!pipeline.valid()||!src.valid()||!dst.valid()||src.id==dst.id||
 !sw||!sh||!dw||!dh||mode>3||!dev.gpuHealthy())return false;
 if(!dev.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 if(!dev.bindComputeStorageTexture(0,dst))return false;
 dev.setComputeTexture(dev.info().backend==gfx::Backend::Metal?4:0,src);
 uint32_t u[8]={sw,sh,dw,dh,x,y,mode,reversed?1u:0u};
 dev.setComputeUniforms(u,sizeof u);
 return dev.dispatchChecked(dw,dh);
}
// Host guarantees physical extents and visibility between dispatches.
inline bool buildStreamingDepth(gfx::Device& dev,gfx::ComputeHandle pipeline,
 gfx::TextureHandle source,gfx::TextureHandle atlas,const CompactAtlas& layout,
 const gfx::TextureHandle (&scratch)[2],bool reversed){
 if(!planDepthScratch(layout,~uint64_t(0)))return false;
 const auto& base=layout.levels[0];
 if(!dispatchStreamingDepth(dev,pipeline,source,atlas,base.width,base.height,
 base.width,base.height,base.x,base.y,0,reversed))return false;
 for(uint32_t i=1;i<layout.count;++i){
  const auto& prev=layout.levels[i-1];const auto& r=layout.levels[i];
  auto dst=scratch[(i-1)%2];auto src=i==1?source:scratch[(i-2)%2];
  if(!dispatchStreamingDepth(dev,pipeline,src,dst,prev.width,prev.height,
  r.width,r.height,0,0,i==1?1:2,reversed))return false;
  if(!dispatchStreamingDepth(dev,pipeline,dst,atlas,r.width,r.height,
  r.width,r.height,r.x,r.y,3,false))return false;
 }
 return true;
}
}
