#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiSpatialGpu.h"
#include "LumaWeaveDdgiUpdatePass.h"
namespace aiverse::render::hybrid {
inline std::string ddgiHitQuerySource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V4 float4
#define V3 float3
#define U4 uint4
#define FINITE(v) all(isfinite(v))
struct Query {float4 position,normal,outgoing;uint4 metadata;};
kernel void ddgiHitQuery(device const float4* rays [[buffer(0)]],device const float4* hits [[buffer(1)]],
 device Query* queries [[buffer(2)]],constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
#define V4 vec4
#define V3 vec3
#define U4 uvec4
#define FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
struct Query {vec4 position,normal,outgoing;uvec4 metadata;};
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer Rays {vec4 rays[];};
layout(std430,binding=13) readonly buffer Hits {vec4 hits[];};
layout(std430,binding=14) writeonly buffer Queries {Query queries[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.x)return;
 Query q;q.position=V4(0.0);q.normal=V4(0.0);q.outgoing=V4(0.0);q.metadata=U4(i,u.y,u.z,u.w);
 V4 o=rays[i*2u],d=rays[i*2u+1u],h=hits[i*2u],n=hits[i*2u+1u];
 if(h.y==1.0&&h.x>=0.0&&n.w>0.0&&FINITE(o)&&FINITE(d)&&FINITE(h)&&FINITE(n)&&dot(d.xyz,d.xyz)>1e-8&&dot(n.xyz,n.xyz)>1e-8){
  V3 dir=normalize(d.xyz),p=o.xyz+dir*h.x;
  if(FINITE(p)){q.position=V4(p,1.0);q.normal=V4(normalize(n.xyz),1.0);q.outgoing=V4(-dir,1.0);}
 }
 queries[i]=q;
}
)S";
}
inline gfx::ComputeHandle createDdgiHitQueryPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiHitQuerySource(true),g=ddgiHitQuerySource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI hit queries";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiHitQueries(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle rays,gfx::BufferHandle hits,
 gfx::BufferHandle queries,uint32_t count,uint32_t capacity,uint32_t gridSlot,uint64_t revision){
 if(!pipeline.valid()||!count||count>capacity||count>UINT32_MAX/2||!revision||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={rays,hits,queries};
 for(int i=0;i<3;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<3;++i)d.setComputeBuffer(i,h[i]);
 uint32_t u[]={count,gridSlot,uint32_t(revision),uint32_t(revision>>32)};
 d.setComputeUniforms(u,sizeof u);return d.dispatchChecked(count,1);
}
// Callable provider for runDdgiUpdate; borrowed resources must share device and lifetime.
struct DdgiHitProvider {
 DdgiSpatialGpu& cache;
 gfx::ComputeHandle queryPipeline;
 gfx::BufferHandle queries;
 uint32_t capacity{},gridSlot{};
 uint64_t lighting{},maxOps{};
 float facing{0.5f};
 bool operator()(gfx::Device& d,const DdgiVolume& v,DdgiUpdateBatch batch,
 gfx::BufferHandle rays,gfx::BufferHandle hits,gfx::BufferHandle surfaces,uint32_t count){
  if(uint64_t(batch.probes)*batch.raysPerProbe!=count||!surfaces.valid()||
   surfaces.id==rays.id||surfaces.id==hits.id||surfaces.id==queries.id)return false;
  return dispatchDdgiHitQueries(d,queryPipeline,rays,hits,queries,count,capacity,gridSlot,v.revision())&&
   cache.dispatch(queries,surfaces,count,capacity,v.desc().grid,gridSlot,v.revision(),lighting,facing,maxOps);
 }
};
}
