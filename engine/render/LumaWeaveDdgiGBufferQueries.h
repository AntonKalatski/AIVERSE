#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiSampleDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiGBufferUniforms {
 float inverseViewProjection[4][4]{}; // rows
 float gridFromWorld[3][4]{};
 float eye[4]{};
 float depthParams[4]{}; // NDC scale, bias, clear depth, UV Y sign
 uint32_t extent[4]{}; // width, height, grid slot, reserved
 uint32_t revision[4]{};
};
static_assert(sizeof(DdgiGBufferUniforms)==176);
inline std::string ddgiGBufferSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V2 float2
#define V3 float3
#define V4 float4
#define U2 uint2
#define U4 uint4
#define READ(t,p) t.read(p)
#define FINITE(v) all(isfinite(v))
struct Query {float4 position,normal,outgoing;uint4 metadata;};
struct U {float4 inv[4],grid[3],eye,depthParams;uint4 extent,revision;};
kernel void ddgiGBuffer(texture2d<float,access::read> depth [[texture(4)]],
 texture2d<float,access::read> surface [[texture(5)]],device Query* queries [[buffer(0)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
#define V2 vec2
#define V3 vec3
#define V4 vec4
#define U2 uvec2
#define U4 uvec4
#define READ(t,p) texelFetch(t,ivec2(p),0)
#define FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
struct Query {vec4 position,normal,outgoing;uvec4 metadata;};
layout(local_size_x=64) in;
layout(binding=4) uniform sampler2D depth;
layout(binding=5) uniform sampler2D surface;
layout(std430,binding=12) writeonly buffer Queries {Query queries[];};
layout(std140,binding=16) uniform U {vec4 inv[4],grid[3],eye,depthParams;uvec4 extent,revision;} u;
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.extent.x*u.extent.y)return;
 U2 p=U2(i%u.extent.x,i/u.extent.x);
 Query q;q.position=V4(0.0);q.normal=V4(0.0);q.outgoing=V4(0.0);
 q.metadata=U4(i,u.extent.z,u.revision.x,u.revision.y);
 queries[i]=q;
 float z=READ(depth,p).x;V4 s=READ(surface,p);
 if(!FINITE(s)||!(s.z>=0.02&&s.z<=1.0)||!(z>=0.0&&z<=1.0)||abs(z-u.depthParams.z)<1e-7)return;
 V2 uv=(V2(p)+V2(0.5))/V2(u.extent.xy);
 V4 clip=V4(uv.x*2.0-1.0,(uv.y*2.0-1.0)*u.depthParams.w,z*u.depthParams.x+u.depthParams.y,1.0);
 V4 h=V4(dot(u.inv[0],clip),dot(u.inv[1],clip),dot(u.inv[2],clip),dot(u.inv[3],clip));
 if(!FINITE(h)||abs(h.w)<1e-8)return;
 V3 world=h.xyz/h.w;
 V3 n=V3(s.xy,1.0-abs(s.x)-abs(s.y));
 if(n.z<0.0)n.xy=(V2(1.0)-abs(n.yx))*V2(n.x>=0.0?1.0:-1.0,n.y>=0.0?1.0:-1.0);
 V4 wp=V4(world,1.0),wn=V4(normalize(n),0.0),wo=V4(u.eye.xyz-world,0.0);
 V3 local=V3(dot(u.grid[0],wp),dot(u.grid[1],wp),dot(u.grid[2],wp));
 V3 normal=V3(dot(u.grid[0],wn),dot(u.grid[1],wn),dot(u.grid[2],wn));
 V3 outgoing=V3(dot(u.grid[0],wo),dot(u.grid[1],wo),dot(u.grid[2],wo));
 if(!FINITE(local)||!FINITE(normal)||!FINITE(outgoing)||dot(normal,normal)<1e-8||dot(outgoing,outgoing)<1e-8)return;
 q.position=V4(local,1.0);q.normal=V4(normalize(normal),1.0);q.outgoing=V4(normalize(outgoing),s.z);
 queries[i]=q;
}
)S";
}
inline gfx::ComputeHandle createDdgiGBufferPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiGBufferSource(true),g=ddgiGBufferSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI GBuffer queries";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiGBuffer(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::TextureHandle depth,gfx::TextureHandle surface,
 gfx::BufferHandle queries,const DdgiGBufferUniforms& u,uint32_t capacity){
 uint64_t n=uint64_t(u.extent[0])*u.extent[1];
 if(!pipeline.valid()||!depth.valid()||!surface.valid()||depth.id==surface.id||!queries.valid()||!n||n>capacity||n>UINT32_MAX||!d.gpuHealthy())return false;
 for(auto& row:u.inverseViewProjection)for(float x:row)if(!std::isfinite(x))return false;
 for(auto& row:u.gridFromWorld)for(float x:row)if(!std::isfinite(x))return false;
 for(float x:u.eye)if(!std::isfinite(x))return false;
 for(float x:u.depthParams)if(!std::isfinite(x))return false;
 if(std::abs(u.depthParams[3])!=1||u.depthParams[0]<=0||u.depthParams[2]<0||u.depthParams[2]>1||(!u.revision[0]&&!u.revision[1]))return false;
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 int base=d.info().backend==gfx::Backend::Metal?4:0;
 d.setComputeTexture(base,depth);d.setComputeTexture(base+1,surface);d.setComputeBuffer(0,queries);
 d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(uint32_t(n),1);
}
}
