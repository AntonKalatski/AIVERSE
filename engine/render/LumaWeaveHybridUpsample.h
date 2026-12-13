#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "../gfx/Gfx.h"
#include <string>
namespace aiverse::render::hybrid {
inline constexpr char upsampleBody[]=R"S(
vec3 decodeOct(vec2 e){
 vec2 f=clamp(e,vec2(-1.0),vec2(1.0));
 vec3 n=vec3(f,1.0-abs(f.x)-abs(f.y));
 if(n.z<0.0)n.xy=(1.0-abs(n.yx))*vec2(n.x>=0.0?1.0:-1.0,n.y>=0.0?1.0:-1.0);
 return normalize(n);
}
vec4 reconstruct(ivec2 p){
 float z=DEPTH(p);
 vec4 center=SURFACE(p);
 if(center.z<0.02)return params.z>0.5?vec4(1.0,0.0,0.0,0.0):vec4(0.0);
 vec3 n=decodeOct(center.xy);
 vec2 q=(vec2(p)+0.5)*vec2(extent.zw)/vec2(extent.xy)-0.5;
 ivec2 origin=ivec2(floor(q));
 vec2 frac=q-floor(q);
 vec4 sum=vec4(0.0);float total=0.0;
 for(int y=0;y<2;++y)for(int x=0;x<2;++x){
  ivec2 k=clamp(origin+ivec2(x,y),ivec2(0),ivec2(extent.zw)-1);
  ivec2 guide=clamp(ivec2((vec2(k)+0.5)*vec2(extent.xy)/vec2(extent.zw)),ivec2(0),ivec2(extent.xy)-1);
  if(SURFACE(guide).z<0.02)continue;
  float dz=abs(DEPTH(guide)-z);
  vec4 neighbor=SURFACE(guide);
  if(neighbor.z<0.02)continue;
  float nd=max(dot(n,decodeOct(neighbor.xy)),0.0);
  float w=(x==0?1.0-frac.x:frac.x)*(y==0?1.0-frac.y:frac.y);
  w*=exp(-dz*params.x)*pow(nd,params.y);
  sum+=LOW(k)*w;total+=w;
 }
 if(total<0.00001)return params.z>0.5?vec4(1.0,0.0,0.0,0.0):vec4(0.0);
 return sum/total;
}
)S";
inline std::string upsampleGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D low;
layout(binding=5) uniform sampler2D depth;
layout(binding=6) uniform sampler2D surface;
layout(std140,binding=16) uniform Params{uvec4 extent;vec4 params;};
#define LOW(p) texelFetch(low,p,0)
#define DEPTH(p) texelFetch(depth,p,0).r
#define SURFACE(p) texelFetch(surface,p,0)
)S")+upsampleBody+R"S(
void main(){ivec2 p=ivec2(gl_GlobalInvocationID.xy);
 if(any(greaterThanEqual(p,ivec2(extent.xy))))return;
 imageStore(dst,p,reconstruct(p));}
)S";
}
inline std::string upsampleMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define LOW(p) low.read(uint2(p))
#define DEPTH(p) depth.read(uint2(p)).r
#define SURFACE(p) surface.read(uint2(p))
struct Params{uint4 extent;float4 params;};
struct Reconstruction{
 texture2d<float,access::read> low,depth,surface;
 uint4 extent;float4 params;
)S"))+upsampleBody+AIVERSE_MSL_SOURCE(R"S(
};
kernel void upsampleMain(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> low [[texture(4)]],
 texture2d<float,access::read> depth [[texture(5)]],
 texture2d<float,access::read> surface [[texture(6)]],
 constant Params& u [[buffer(8)]],uint2 p [[thread_position_in_grid]]){
 if(any(p>=u.extent.xy))return;
 Reconstruction r{low,depth,surface,u.extent,u.params};
 dst.write(r.reconstruct(int2(p)),p);
}
)S");
}
inline gfx::ComputeHandle createUpsamplePipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=upsampleMetal(),g=upsampleGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid edge aware upsample";
 d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return dev.createCompute(d);
}
struct alignas(16) UpsampleUniforms{uint32_t extent[4];float params[4];};
inline bool dispatchUpsample(gfx::Device& dev,gfx::ComputeHandle pipeline,
 gfx::TextureHandle low,gfx::TextureHandle depth,gfx::TextureHandle surface,gfx::TextureHandle dst,
 uint32_t w,uint32_t h,uint32_t lw,uint32_t lh,float depthScale,float normalPower,bool contact){
 if(!pipeline.valid()||!dst.valid()||!w||!h||!lw||!lh||lw>w||lh>h||
 !(depthScale>=0)||!(normalPower>0)||!dev.gpuHealthy())return false;
 for(auto t:{low,depth,surface})if(!t.valid()||t.id==dst.id)return false;
 if(!dev.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 if(!dev.bindComputeStorageTexture(0,dst))return false;
 int b=dev.info().backend==gfx::Backend::Metal?4:0;
 dev.setComputeTexture(b,low);dev.setComputeTexture(b+1,depth);dev.setComputeTexture(b+2,surface);
 UpsampleUniforms u{{w,h,lw,lh},{depthScale,normalPower,contact?1.f:0.f,0}};
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(w,h);
}
}
