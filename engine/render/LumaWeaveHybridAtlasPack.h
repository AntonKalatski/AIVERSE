#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridCompactAtlas.h"
#include "LumaWeaveHybridDepthResources.h"
namespace aiverse::render::hybrid {
inline constexpr char packMetal[]=AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
kernel void packDepth(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> src [[texture(4)]],
 constant uint4& rect [[buffer(8)]],uint2 p [[thread_position_in_grid]]) {
 if(any(p>=rect.zw)) return;
 dst.write(src.read(p),p+rect.xy);
}
)MSL");
inline constexpr char packGLSL[]=R"GLSL(
#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rg32f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D src;
layout(std140,binding=16) uniform Params { uvec4 rect; };
void main(){
 uvec2 p=gl_GlobalInvocationID.xy;
 if(any(greaterThanEqual(p,rect.zw))) return;
 imageStore(dst,ivec2(p+rect.xy),texelFetch(src,ivec2(p),0));
}
)GLSL";
inline gfx::ComputeHandle createPackPipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()) return {};
 if(dev.info().backend!=gfx::Backend::Metal && dev.info().backend!=gfx::Backend::Vulkan) return {};
 gfx::ComputeDesc d{};d.msl=packMetal;d.glsl=packGLSL;
 d.label="LumaWeave compact atlas pack";
 d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;
 return dev.createCompute(d);
}
// Caller owns atlas and pipeline; atlas must match layout and use RG32F storage.
// Call outside render pass, after successful depth build.
inline bool packDepthAtlas(gfx::Device& dev,gfx::ComputeHandle pipeline,
 const DepthResources& src,gfx::TextureHandle atlas,const CompactAtlas& layout){
 if(!pipeline.valid()||!atlas.valid()||!layout.count||
 layout.count>layout.levels.size()||layout.count!=src.count()||!dev.gpuHealthy()) return false;
 for(uint32_t i=0;i<layout.count;++i){
  auto t=src.level(i);const auto& r=layout.levels[i];
  if(!t.valid()||t.id==atlas.id||!r.width||!r.height||
   uint64_t(r.x)+r.width>layout.width||uint64_t(r.y)+r.height>layout.height) return false;
 }
 for(uint32_t i=0;i<layout.count;++i){
  const auto& r=layout.levels[i];
  if(!dev.beginCompute(pipeline)) return false;
  struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
  if(!dev.bindComputeStorageTexture(0,atlas)) return false;
  dev.setComputeTexture(dev.info().backend==gfx::Backend::Metal?4:0,src.level(i));
  const uint32_t rect[4]={r.x,r.y,r.width,r.height};
  dev.setComputeUniforms(rect,sizeof rect);
  if(!dev.dispatchChecked(r.width,r.height)) return false;
 }
 return true;
}
}
