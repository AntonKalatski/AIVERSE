#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "../gfx/Gfx.h"
#include <string>
namespace aiverse::render::hybrid {
inline constexpr char resolveBody[]=R"S(
 if(any(GE(p,u.xy))) return;
 vec4 hit=LOAD_HIT(p);
 float c=hit.x==1.0?clamp(hit.w,0.0,1.0):0.0;
 vec4 outColor=vec4(0.0);
 if(u.z==2u) {
  // Contact visibility: unknown/offscreen rays remain unoccluded.
  outColor=vec4(1.0-c,0.0,0.0,c);
 } else if(c>0.0){
  vec2 uv=clamp(hit.yz,vec2(0.0),vec2(1.0));
  uvec2 q=min(uvec2(uv*vec2(SCENE_SIZE)),SCENE_SIZE-uvec2(1));
  outColor=vec4(max(LOAD_SCENE(q).rgb,vec3(0.0))*c,c);
 }
 STORE(outColor);
)S";
inline std::string resolveGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D hits;
layout(binding=5) uniform sampler2D scene;
layout(std140,binding=16) uniform Params { uvec4 u; };
#define GE(a,b) greaterThanEqual(a,b)
#define LOAD_HIT(p) texelFetch(hits,ivec2(p),0)
#define LOAD_SCENE(p) texelFetch(scene,ivec2(p),0)
#define SCENE_SIZE uvec2(textureSize(scene,0))
#define STORE(v) imageStore(dst,ivec2(p),v)
void main(){uvec2 p=gl_GlobalInvocationID.xy;
)S")+resolveBody+"}";
}
inline std::string resolveMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define GE(a,b) ((a)>=(b))
#define LOAD_HIT(p) hits.read(p)
#define LOAD_SCENE(p) scene.read(p)
#define SCENE_SIZE uint2(scene.get_width(),scene.get_height())
#define STORE(v) dst.write(v,p)
kernel void resolveMain(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> hits [[texture(4)]],
 texture2d<float,access::read> scene [[texture(5)]],
 constant uint4& u [[buffer(8)]],uint2 p [[thread_position_in_grid]]){
)S"))+resolveBody+"}";
}
inline gfx::ComputeHandle createResolvePipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=resolveMetal(),g=resolveGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="LumaWeave hybrid resolve";
 d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;
 return dev.createCompute(d);
}
// Caller supplies pre-effect linear HDR scene color, matching hit/output
// extents and an RGBA16F storage output. Never feed this output back as scene.
inline bool dispatchResolve(gfx::Device& dev,gfx::ComputeHandle pipeline,
 gfx::TextureHandle hits,gfx::TextureHandle scene,gfx::TextureHandle output,
 uint32_t w,uint32_t h,uint32_t mode){
 if(!pipeline.valid()||!hits.valid()||!scene.valid()||!output.valid()||
 output.id==hits.id||output.id==scene.id||!w||!h||mode>2||
 !dev.supportsCompute()||!dev.gpuHealthy())return false;
 if(!dev.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 if(!dev.bindComputeStorageTexture(0,output))return false;
 int base=dev.info().backend==gfx::Backend::Metal?4:0;
 dev.setComputeTexture(base,hits);dev.setComputeTexture(base+1,scene);
 uint32_t u[4]={w,h,mode,0};dev.setComputeUniforms(u,sizeof u);
 return dev.dispatchChecked(w,h);
}
}
