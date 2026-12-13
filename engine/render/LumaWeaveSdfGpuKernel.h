#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveSdfGpuNormals.h"
#include <array>
#include <cstdint>
namespace aiverse::render::hybrid {
struct alignas(16) SdfGpuRay { float origin[4]{},direction[4]{}; };
struct alignas(16) SdfGpuHit { float trace[4]{},normal[4]{}; };
struct alignas(16) SdfGpuTraceUniforms {
 float levels[16][4]{};
 float params[4]{}; // distance, epsilon, truncation, error
 uint32_t counts[4]{}; // ray count, level count, table mask, physical capacity
 uint32_t limits[4]{}; // steps, remaining reserved
};
static_assert(sizeof(SdfGpuRay)==32&&sizeof(SdfGpuHit)==32&&sizeof(SdfGpuTraceUniforms)==304);
inline std::string sdfGpuKernelSource(bool metal){
 if(metal)return std::string(AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct SdfU { float4 levels[16];float4 params;uint4 counts;uint4 limits; };
)S"))+sdfGpuNormalSource(true)+AIVERSE_MSL_SOURCE(R"S(
kernel void sdfBatch(device const uint4* pages [[buffer(0)]],
 device const uint* bricks [[buffer(1)]],device const float4* rays [[buffer(2)]],
 device float4* hits [[buffer(3)]],constant SdfU& u [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
 if(i>=u.counts.x)return;
 float3 o=rays[i*2u].xyz,d=rays[i*2u+1u].xyz;
 float4 t=sdfTrace(pages,bricks,u.levels,o,d,u.params.x,u.params.y,u.params.z,u.params.w,u.counts.y,u.counts.z,u.counts.w,u.limits.x);
 float4 n=float4(0.0);
 if(t.y==1.0){uint l=uint(t.z);n=sdfNormal(pages,bricks,o+normalize(d)*t.x,d,u.levels[l].xyz,l,u.counts.z,u.counts.w,u.levels[l].w,u.params.z,u.params.w);}
 hits[i*2u]=t;hits[i*2u+1u]=n;
}
)S");
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer Pages {uvec4 pages[];};
layout(std430,binding=13) readonly buffer Bricks {uint bricks[];};
layout(std430,binding=14) readonly buffer Rays {vec4 rays[];};
layout(std430,binding=15) writeonly buffer Hits {vec4 hits[];};
layout(std140,binding=16) uniform SdfU {vec4 levels[16];vec4 params;uvec4 counts;uvec4 limits;};
)S")+sdfGpuNormalSource(false)+R"S(
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=counts.x)return;
 vec3 o=rays[i*2u].xyz,d=rays[i*2u+1u].xyz;
 vec4 t=sdfTrace(o,d,params.x,params.y,params.z,params.w,counts.y,counts.z,counts.w,limits.x);
 vec4 n=vec4(0.0);
 if(t.y==1.0){uint l=uint(t.z);n=sdfNormal(o+normalize(d)*t.x,d,levels[l].xyz,l,counts.z,counts.w,levels[l].w,params.z,params.w);}
 hits[i*2u]=t;hits[i*2u+1u]=n;
}
)S";
}
}
