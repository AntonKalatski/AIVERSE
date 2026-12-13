#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridEvidenceConvert.h"
#include "LumaWeaveHybridAoComputeBackend.h"
#include "HybridAoReceiverRegion.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAoReceiverParams{
 float inverseViewProjection[16];
 uint32_t dimensions[4]; // low width,height, full width,height
 float settings[4]; // radius,bias,epsilon, clear depth
 uint32_t flags[4]; // flip Y, zero-to-one clip depth, region enabled, vertical bound
 float receiverBounds[4]{}; // strict interior in render-space X/Z
 float receiverYBounds[4]{}; // minY,maxY,0,0
};
static_assert(sizeof(HybridAoReceiverParams)==144);
inline constexpr char hybridAoReceiverBody[]=R"S(
 if(i>=dimensions.x*dimensions.y)return;
 vec2 uv=(vec2(float(i%dimensions.x),float(i/dimensions.x))+vec2(0.5))/vec2(dimensions.xy);
 uvec2 pixel=min(uvec2(uv*vec2(dimensions.zw)),dimensions.zw-uvec2(1u));
 float depth=DEPTH(pixel);vec4 surface=SURFACE(pixel);
 Receiver r;r.positionRadius=vec4(0.0);r.normalBias=vec4(0.0);r.settings=vec4(0.0);
 if(depth>=0.0&&depth<=1.0&&abs(depth-settings.w)>1e-7&&surface.z>=0.02&&surface.z<=1.0&&abs(surface.x)<=1.0&&abs(surface.y)<=1.0){
 vec2 xy=(vec2(pixel)+vec2(0.5))/vec2(dimensions.zw)*2.0-1.0;
 if(flags.x==1u)xy.y=-xy.y;
 vec4 p=inverseViewProjection*vec4(xy,flags.y==1u?depth:depth*2.0-1.0,1.0);
 if(abs(p.w)>1e-8){
 vec3 pos=p.xyz/p.w;
 vec3 n=vec3(surface.xy,1.0-abs(surface.x)-abs(surface.y));
 if(n.z<0.0){vec2 old=n.xy;n.x=(1.0-abs(old.y))*(old.x>=0.0?1.0:-1.0);n.y=(1.0-abs(old.x))*(old.y>=0.0?1.0:-1.0);}
 if(abs(pos.x)<=1e6&&abs(pos.y)<=1e6&&abs(pos.z)<=1e6&&
    (flags.z==0u||(pos.x>receiverBounds.x&&pos.z>receiverBounds.y&&pos.x<receiverBounds.z&&pos.z<receiverBounds.w&&
      (flags.w==0u||(pos.y>receiverYBounds.x&&pos.y<receiverYBounds.y))))){
 r.positionRadius=vec4(pos,settings.x);r.normalBias=vec4(normalize(n),settings.y);r.settings.x=settings.z;
 }
 }
 }outputs[i]=r;
)S";
inline std::string hybridAoReceiverGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Receiver{vec4 positionRadius,normalBias,settings;};
layout(binding=4) uniform sampler2D depthTex;
layout(binding=5) uniform sampler2D surfaceTex;
layout(std430,binding=12) writeonly buffer A{Receiver outputs[];};
layout(std140,binding=16) uniform Params{mat4 inverseViewProjection;uvec4 dimensions;vec4 settings;uvec4 flags;vec4 receiverBounds;vec4 receiverYBounds;};
#define DEPTH(p) texelFetch(depthTex,ivec2(p),0).r
#define SURFACE(p) texelFetch(surfaceTex,ivec2(p),0)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoReceiverBody+"}";
}
inline std::string hybridAoReceiverMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
struct Receiver{float4 positionRadius,normalBias,settings;};
struct Params{float4x4 inverseViewProjection;uint4 dimensions;float4 settings;uint4 flags;float4 receiverBounds;float4 receiverYBounds;};
#define DEPTH(p) depthTex.read(p)
#define SURFACE(p) surfaceTex.read(p)
kernel void cs_main(depth2d<float> depthTex [[texture(0)]],texture2d<float> surfaceTex [[texture(1)]],device Receiver* outputs [[buffer(0)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 auto inverseViewProjection=u.inverseViewProjection;uint4 dimensions=u.dimensions,flags=u.flags;float4 settings=u.settings,receiverBounds=u.receiverBounds,receiverYBounds=u.receiverYBounds;
)S"))+hybridAoReceiverBody+"}";
}
inline gfx::ComputeHandle createHybridAoReceivers(gfx::Device& dev){
 if(!hybridAoComputeBackend(dev,1,2))return {};
 auto g=hybridAoReceiverGLSL(),m=hybridAoReceiverMetal();gfx::ComputeDesc d{};d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid AO G-buffer receivers";d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;d.localSizeX=64;d.localSizeY=1;return createHybridAoPortableCompute(dev,d,1u,3u);
}
inline bool dispatchHybridAoReceivers(gfx::Device& dev,gfx::ComputeHandle p,gfx::TextureHandle depth,gfx::TextureHandle surface,HybridLightingBuffer out,const HybridAoReceiverParams& u,uint64_t budget){
 uint64_t n=uint64_t(u.dimensions[0])*u.dimensions[1];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!depth.valid()||!surface.valid()||depth.id==surface.id||!out.handle.valid()||!n||n>UINT32_MAX||n>budget||n>out.bytes/48||!u.dimensions[2]||!u.dimensions[3]||u.dimensions[0]>u.dimensions[2]||u.dimensions[1]>u.dimensions[3]||u.flags[0]>1||u.flags[1]>1||!(u.settings[0]>0&&u.settings[0]<=1e6&&u.settings[1]>=0&&u.settings[1]<u.settings[0]&&u.settings[2]>0&&u.settings[2]<u.settings[0]&&u.settings[3]>=0&&u.settings[3]<=1))return false;
 if(u.flags[2]>1||u.flags[3]>u.flags[2]||
    (u.flags[2]&&!validHybridAoReceiverBounds(u.receiverBounds))||
    (u.flags[3]&&!validHybridAoReceiverYBounds(u.receiverYBounds)))return false;
 for(float v:u.inverseViewProjection)if(!std::isfinite(v))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeTexture(0,depth);dev.setComputeTexture(1,surface);dev.setComputeBuffer(0,out.handle);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
// Host certifies texture dimensions, depth convention and matching TLAS
// coordinate frame. Signed octahedral world normals; invalid sky emits zero.
}
