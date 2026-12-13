#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridDepthDispatch.h"
#include "LumaWeaveHybridDepthResources.h"
namespace aiverse::render::hybrid {
inline constexpr char depthRhiMetal[] = AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
kernel void hybridDepthMain(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> src [[texture(4)]],
 constant uint4& flags [[buffer(8)]],uint2 p [[thread_position_in_grid]]) {
 if(any(p>=uint2(dst.get_width(),dst.get_height()))) return;
 float2 r=float2(1,0);
 if(flags.y==0u){
  float z=src.read(p).r;
  if(flags.x!=0u) z=1.0f-z;
  r=float2(z);
 }else{
  uint2 size=uint2(src.get_width(),src.get_height());
  for(uint y=0;y<2;++y) for(uint x=0;x<2;++x){
   uint2 q=p*2+uint2(x,y);
   if(all(q<size)){float2 d=src.read(q).rg;r=float2(min(r.x,d.x),max(r.y,d.y));}
  }
 }
 dst.write(float4(r,0,0),p);
}
)MSL");
inline gfx::ComputeHandle createDepthPipeline(gfx::Device& dev) {
    if(!dev.supportsCompute()||!dev.gpuHealthy()) return {};
    if(dev.info().backend!=gfx::Backend::Metal &&
       dev.info().backend!=gfx::Backend::Vulkan) return {};
    gfx::ComputeDesc desc{};
    desc.msl=depthRhiMetal;desc.glsl=depthRhiGLSL;
    desc.label="LumaWeave hybrid depth";
    desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;
    return dev.createCompute(desc);
}
// Source must be a readable float depth image of key extent.
// Caller owns pipeline and resources, and must establish inter-dispatch
// visibility through the backend's compute encoder ordering.
inline bool buildDepthPyramid(gfx::Device& dev,gfx::ComputeHandle pipeline,
    gfx::TextureHandle source,const ViewResourceKey& key,DepthResources& resources) {
    if(!resources.matches(key)||!source.valid()||!pipeline.valid()) return false;
    uint32_t w=key.width,h=key.height;
    for(uint32_t i=0;i<resources.count();++i) {
        auto dst=resources.level(i);
        if(!dispatchDepthLevel(dev,pipeline,source,dst,w,h,key.reversedZ,i!=0))
            return false;
        source=dst;w=(w+1)/2;h=(h+1)/2;
    }
    return true;
}
}
