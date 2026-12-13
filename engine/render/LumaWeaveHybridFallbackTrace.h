#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveSdfGpuNormals.h"
#include <cstdint>
namespace aiverse::render::hybrid {
struct alignas(16) FallbackTraceUniforms {
 float levels[16][4]{};
 float params[4]{}; // limit, epsilon, truncation, error
 uint32_t counts[4]{}; // queue capacity, levels, page mask, brick capacity
 uint32_t limits[4]{}; // steps
 float rows[3][4]{}; // camera-to-grid rigid transform
};
static_assert(sizeof(FallbackTraceUniforms)==352);
inline std::string fallbackTraceSource(bool metal){
 if(metal)return std::string(AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct Record {float4 origin,direction;uint4 source;};
struct Result {float4 trace,normal;uint4 source;};
struct U {float4 levels[16];float4 params;uint4 counts,limits;float4 rows[3];};
)S"))+sdfGpuNormalSource(true)+AIVERSE_MSL_SOURCE(R"S(
kernel void fallbackTrace(device const uint4* pages [[buffer(0)]],device const uint* bricks [[buffer(1)]],
 device const Record* queue [[buffer(2)]],device const uint* counter [[buffer(3)]],
 device Result* hits [[buffer(4)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=min(counter[0],u.counts.x))return;
 Record r=queue[i];float4 p=float4(r.origin.xyz,1),v=float4(r.direction.xyz,0);
 float3 o=float3(dot(u.rows[0],p),dot(u.rows[1],p),dot(u.rows[2],p));
 float3 d=float3(dot(u.rows[0],v),dot(u.rows[1],v),dot(u.rows[2],v));
 float4 t=sdfTrace(pages,bricks,u.levels,o,d,min(r.direction.w,u.params.x),u.params.y,u.params.z,u.params.w,u.counts.y,u.counts.z,u.counts.w,u.limits.x);
 float4 n=float4(0);
 if(t.y==1.0){uint l=uint(t.z);n=sdfNormal(pages,bricks,o+normalize(d)*t.x,d,u.levels[l].xyz,l,u.counts.z,u.counts.w,u.levels[l].w,u.params.z,u.params.w);}
 hits[i]={t,n,r.source};
}
)S");
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Record {vec4 origin,direction;uvec4 source;};
struct Result {vec4 trace,normal;uvec4 source;};
layout(std430,binding=0) readonly buffer Pages {uvec4 pages[];};
layout(std430,binding=1) readonly buffer Bricks {uint bricks[];};
layout(std430,binding=2) readonly buffer Queue {Record queue[];};
layout(std430,binding=3) readonly buffer Counter {uint counter;};
layout(std430,binding=4) writeonly buffer Hits {Result hits[];};
layout(std140,binding=8) uniform U {vec4 levels[16];vec4 params;uvec4 counts,limits;vec4 rows[3];};
)S")+sdfGpuNormalSource(false)+R"S(
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=min(counter,counts.x))return;
 Record r=queue[i];vec4 p=vec4(r.origin.xyz,1),v=vec4(r.direction.xyz,0);
 vec3 o=vec3(dot(rows[0],p),dot(rows[1],p),dot(rows[2],p));
 vec3 d=vec3(dot(rows[0],v),dot(rows[1],v),dot(rows[2],v));
 vec4 t=sdfTrace(o,d,min(r.direction.w,params.x),params.y,params.z,params.w,counts.y,counts.z,counts.w,limits.x);
 vec4 n=vec4(0);
 if(t.y==1.0){uint l=uint(t.z);n=sdfNormal(o+normalize(d)*t.x,d,levels[l].xyz,l,counts.z,counts.w,levels[l].w,params.z,params.w);}
 hits[i]=Result(t,n,r.source);
}
)S";
}
}
