#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiSampling.h"
#include "LumaWeaveDdgiAtlasSampling.h"
#include "LumaWeaveHybridRadianceQuery.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiSampleUniforms {
 uint32_t dims[4]{},irrTile[4]{},visTile[4]{},identity[4]{};
 float originSpacing[4]{},params[4]{};
};
static_assert(sizeof(DdgiSampleUniforms)==96);
inline std::string ddgiSamplePassSource(bool metal){
 auto helper=ddgiSamplingSource(metal);
 // Metal requires explicit resource arguments in the sampling function.
 if(metal){
  auto p=helper.find("ddgiSample(");
  helper.insert(p+11,"texture2d<float,access::read> irr,texture2d<float,access::read> vis,device const Probe* probes,uint4 it,uint4 vt,");
 }
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct Probe {float4 offset;uint4 metadata;};
struct Query {float4 position,normal,outgoing;uint4 metadata;};
struct U {uint4 dims,irrTile,visTile,identity;float4 originSpacing,params;};
#define LOAD_IRR(p,uv) ddgiAtlasSample(irr,it,p,uv)
#define LOAD_VIS(p,uv) ddgiAtlasSample(vis,vt,p,uv)
#define PROBE_OFFSET(p) probes[p].offset.xyz
#define PROBE_ENABLED(p) (probes[p].metadata.x!=2u)
)S"):R"S(#version 450
struct Probe {vec4 offset;uvec4 metadata;};
struct Query {vec4 position,normal,outgoing;uvec4 metadata;};
layout(binding=4) uniform sampler2D irr;
layout(binding=5) uniform sampler2D vis;
layout(std430,binding=12) readonly buffer Probes {Probe probes[];};
layout(std430,binding=13) readonly buffer Queries {Query queries[];};
layout(std430,binding=14) writeonly buffer Output {vec4 outputIrr[];};
layout(std140,binding=16) uniform U {uvec4 dims,irrTile,visTile,identity;vec4 originSpacing,params;} u;
#define LOAD_IRR(p,uv) ddgiAtlasSample(irr,u.irrTile,p,uv)
#define LOAD_VIS(p,uv) ddgiAtlasSample(vis,u.visTile,p,uv)
#define PROBE_OFFSET(p) probes[p].offset.xyz
#define PROBE_ENABLED(p) (probes[p].metadata.x!=2u)
)S")+ddgiAtlasSamplingSource(metal)+helper+(metal?AIVERSE_MSL_SOURCE(R"S(
kernel void ddgiSamplePass(texture2d<float,access::read> irr [[texture(4)]],
 texture2d<float,access::read> vis [[texture(5)]],device const Probe* probes [[buffer(0)]],
 device const Query* queries [[buffer(1)]],device float4* outputIrr [[buffer(2)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=u.dims.w)return;
 Query q=queries[i];float4 result=float4(0);
 if(q.position.w>0&&q.normal.w>0&&all(q.metadata.yzw==u.identity.xyz)&&dot(q.normal.xyz,q.normal.xyz)>1e-8)
 result=ddgiSample(irr,vis,probes,u.irrTile,u.visTile,q.position.xyz,normalize(q.normal.xyz),u.originSpacing.xyz,u.dims.xyz,u.originSpacing.w,u.params.x,u.params.y,u.params.z,u.params.w);
 outputIrr[i]=result;
}
)S"):R"S(
layout(local_size_x=64) in;
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=u.dims.w)return;
 Query q=queries[i];vec4 result=vec4(0);
 if(q.position.w>0&&q.normal.w>0&&all(equal(q.metadata.yzw,u.identity.xyz))&&dot(q.normal.xyz,q.normal.xyz)>1e-8)
 result=ddgiSample(q.position.xyz,normalize(q.normal.xyz),u.originSpacing.xyz,u.dims.xyz,u.originSpacing.w,u.params.x,u.params.y,u.params.z,u.params.w);
 outputIrr[i]=result;
}
)S");
}
}
