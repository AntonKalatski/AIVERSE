#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiSpatialIndex.h"
#include "LumaWeaveHybridRadianceQuery.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiSpatialLookupUniforms {
 uint32_t counts[4]{}; // queries, cells, indices, surfaces
 uint32_t identity[4]{}; // grid slot, geometry revision low/high, candidate cap
 float params[4]{}; // cell size, minimum facing
};
static_assert(sizeof(DdgiSpatialLookupUniforms)==48);
inline std::string ddgiSpatialLookupSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V3 float3
#define V4 float4
#define I3 int3
#define U4 uint4
#define MATCH(a,b) all((a)==(b))
#define FINITE(v) all(isfinite(v))
struct Query {float4 position,normal,outgoing;uint4 metadata;};
struct Surface {float4 positionRadius,normal,albedo,direct,emissive;};
struct Cell {int x,y,z;uint first,count,r0,r1,r2;};
struct Lighting {float4 albedo,direct,emissive;};
struct U {uint4 counts,identity;float4 params;};
kernel void ddgiLookup(device const Query* queries [[buffer(0)]],
 device const Cell* cells [[buffer(1)]],device const uint* indices [[buffer(2)]],
 device const Surface* surfaces [[buffer(3)]],device Lighting* output [[buffer(4)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
#define V3 vec3
#define V4 vec4
#define I3 ivec3
#define U4 uvec4
#define MATCH(a,b) all(equal(a,b))
#define FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
struct Query {vec4 position,normal,outgoing;uvec4 metadata;};
struct Surface {vec4 positionRadius,normal,albedo,direct,emissive;};
struct Cell {int x,y,z;uint first,count,r0,r1,r2;};
struct Lighting {vec4 albedo,direct,emissive;};
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Q {Query queries[];};
layout(std430,binding=1) readonly buffer C {Cell cells[];};
layout(std430,binding=2) readonly buffer I {uint indices[];};
layout(std430,binding=3) readonly buffer S {Surface surfaces[];};
layout(std430,binding=4) writeonly buffer O {Lighting outputLighting[];};
#define output outputLighting
layout(std140,binding=8) uniform U {uvec4 counts,identity;vec4 params;} u;
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.counts.x)return;
 Lighting result;result.albedo=V4(0.0);result.direct=V4(0.0);result.emissive=V4(0.0);output[i]=result;
 Query q=queries[i];
 if(q.position.w<=0.0||q.normal.w<=0.0||!MATCH(q.metadata.yzw,u.identity.xyz)||!FINITE(q.position)||!FINITE(q.normal))return;
 V3 f=floor(q.position.xyz/u.params.x);
 if(!FINITE(f)||any(abs(f)>V3(1048576.0)))return;
 I3 c=I3(f);
 uint h=uint(c.x)*73856093u^uint(c.y)*19349663u^uint(c.z)*83492791u;
 uint mask=u.counts.y-1u,slot=(h^(h>>16u))&mask;
 for(uint k=0u;k<32u;++k,slot=(slot+1u)&mask){
  Cell cell=cells[slot];if(cell.count==0u)return;
  if(cell.x!=c.x||cell.y!=c.y||cell.z!=c.z)continue;
  if(cell.first>u.counts.z||cell.count>u.counts.z-cell.first||cell.count>u.identity.w)return;
  float best=0.0;
  for(uint j=0u;j<cell.count;++j){
   uint index=indices[cell.first+j];if(index>=u.counts.w)continue;
   Surface s=surfaces[index];
   float r=s.positionRadius.w,d=length(q.position.xyz-s.positionRadius.xyz),facing=dot(q.normal.xyz,s.normal.xyz);
   if(r<=0.0||d>=r||facing<=u.params.y)continue;
   float score=(1.0-d/r)*clamp((facing-u.params.y)/(1.0-u.params.y),0.0,1.0)*s.normal.w*s.albedo.w;
   if(score>best){best=score;result.albedo=V4(s.albedo.xyz,score);result.direct=s.direct;result.emissive=s.emissive;}
  }
  output[i]=result;return;
 }
}
)S";
}
}
