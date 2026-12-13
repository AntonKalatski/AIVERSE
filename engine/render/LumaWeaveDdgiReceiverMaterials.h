#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiGBufferQueries.h"
namespace aiverse::render::hybrid {
// Inputs are linear HDR, same extent: baseColor/metallic, diffuse energy
// fraction (excluding metallic), exact existing diffuse indirect lobe.
inline std::string ddgiReceiverMaterialsSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V4 float4
#define V3 float3
#define U2 uint2
#define READ(t,p) t.read(p)
#define FINITE(v) all(isfinite(v))
struct Query {float4 position,normal,outgoing;uint4 metadata;};
kernel void ddgiReceiver(texture2d<float,access::read> mat [[texture(4)]],
 texture2d<float,access::read> energy [[texture(5)]],texture2d<float,access::read> indirect [[texture(6)]],
 device const Query* queries [[buffer(0)]],device float4* material [[buffer(1)]],
 device float4* weight [[buffer(2)]],device float4* baseline [[buffer(3)]],
 constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
#define V4 vec4
#define V3 vec3
#define U2 uvec2
#define READ(t,p) texelFetch(t,ivec2(p),0)
#define FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
struct Query {vec4 position,normal,outgoing;uvec4 metadata;};
layout(local_size_x=64) in;
layout(binding=4) uniform sampler2D mat;
layout(binding=5) uniform sampler2D energy;
layout(binding=6) uniform sampler2D indirect;
layout(std430,binding=12) readonly buffer Q {Query queries[];};
layout(std430,binding=13) writeonly buffer M {vec4 material[];};
layout(std430,binding=14) writeonly buffer W {vec4 weight[];};
layout(std430,binding=15) writeonly buffer B {vec4 baseline[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.x*u.y)return;
 material[i]=V4(0.0);weight[i]=V4(0.0);baseline[i]=V4(0.0);
 if(queries[i].position.w<=0.0||queries[i].normal.w<=0.0||queries[i].metadata.x!=i)return;
 U2 p=U2(i%u.x,i/u.x);
 V4 m=READ(mat,p),w=READ(energy,p),b=READ(indirect,p);
 if(!FINITE(m)||!FINITE(w)||!FINITE(b)||w.w<=0.0)return;
 material[i]=clamp(m,V4(0.0),V4(1.0));
 weight[i]=V4(clamp(w.xyz,V3(0.0),V3(1.0)),1.0);
 baseline[i]=V4(max(b.xyz,V3(0.0)),1.0);
}
)S";
}
inline gfx::ComputeHandle createDdgiReceiverPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiReceiverMaterialsSource(true),g=ddgiReceiverMaterialsSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI receiver materials";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiReceiver(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::TextureHandle mat,
 gfx::TextureHandle energy,gfx::TextureHandle indirect,gfx::BufferHandle queries,gfx::BufferHandle material,
 gfx::BufferHandle weight,gfx::BufferHandle baseline,uint32_t width,uint32_t height,uint32_t capacity,bool baselineExact){
 uint64_t n=uint64_t(width)*height;
 if(!baselineExact||!pipeline.valid()||!mat.valid()||!energy.valid()||!indirect.valid()||!n||n>capacity||n>UINT32_MAX||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={queries,material,weight,baseline};
 for(int i=0;i<4;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 int base=d.info().backend==gfx::Backend::Metal?4:0;
 d.setComputeTexture(base,mat);d.setComputeTexture(base+1,energy);d.setComputeTexture(base+2,indirect);
 for(int i=0;i<4;++i)d.setComputeBuffer(i,h[i]);
 uint32_t u[4]={width,height,0,0};d.setComputeUniforms(u,sizeof u);return d.dispatchChecked(uint32_t(n),1);
}
}
