#pragma once
#include "../gfx/Gfx.h"
#include <cstdint>
namespace aiverse::render::hybrid {
// Caller owns textures and pipelines, and invokes outside a render pass.
// Separate source/destination levels avoid read/write aliasing.
struct alignas(16) DepthUniforms { uint32_t reversedZ{}, pad[3]{}; };
inline bool dispatchDepthLevel(gfx::Device& dev, gfx::ComputeHandle pipeline,
    gfx::TextureHandle source, gfx::TextureHandle destination,
    uint32_t width, uint32_t height, bool reversedZ, bool reduce) {
    if(!pipeline.valid() || !source.valid() || !destination.valid() ||
       source.id==destination.id || !width || !height ||
       !dev.supportsResidentCompute() || !dev.gpuHealthy()) return false;   // GPU-resident result (WebGPU too)
    if(!dev.beginCompute(pipeline)) return false;
    struct End { gfx::Device& d; ~End(){d.endCompute();} } end{dev};
    if(!dev.bindComputeStorageTexture(0,destination)) return false;
    dev.setComputeTexture(dev.info().backend==gfx::Backend::Metal?4:0,source);
    DepthUniforms u{}; u.reversedZ=reversedZ?1u:0u; u.pad[0]=reduce?1u:0u;
    dev.setComputeUniforms(&u,sizeof u);
    return dev.dispatchChecked(width,height);
}
inline constexpr char depthRhiGLSL[] = R"GLSL(
#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rg32f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D src;
layout(std140,binding=16) uniform Params { uvec4 flags; };
void main(){
 ivec2 p=ivec2(gl_GlobalInvocationID.xy);
 if(any(greaterThanEqual(p,imageSize(dst)))) return;
 vec2 r=vec2(1,0);
 if(flags.y==0u){
  float z=texelFetch(src,p,0).r;
  if(flags.x!=0u) z=1.0-z;
  r=vec2(z);
 }else{
  ivec2 size=textureSize(src,0);
  for(int y=0;y<2;++y) for(int x=0;x<2;++x){
   ivec2 q=p*2+ivec2(x,y);
   if(all(lessThan(q,size))){vec2 d=texelFetch(src,q,0).rg;r=vec2(min(r.x,d.x),max(r.y,d.y));}
  }
 }
 imageStore(dst,p,vec4(r,0,0));
}
)GLSL";
}
