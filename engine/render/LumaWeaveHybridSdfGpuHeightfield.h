#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfGpuGenerate.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfGpuHeightParams {
 float originVoxel[4]; // brick origin xyz, voxel size
 float grid[4]; // terrain x,z origin, step, conservative slope
 uint32_t counts[4]; // brick side, samples, terrain width, terrain height
 float error[4]; // conservative numerical + source error, remaining reserved
};
static_assert(sizeof(SdfGpuHeightParams)==64);
inline constexpr char sdfHeightBody[]=R"S(
 if(i>=counts.y)return;
 outputValues[i]=vec2(-1.0,-1.0);
 uint n=counts.x;
 if(n<7u||n>35u||counts.z<2u||counts.w<2u||grid.z<=0.0||grid.w<0.0)return;
 vec3 p=originVoxel.xyz+(vec3(i%n,(i/n)%n,i/(n*n))-1.0)*originVoxel.w;
 vec2 uv=(p.xz-grid.xy)/grid.z;
 if(!(uv.x>=0.0&&uv.y>=0.0&&uv.x<=float(counts.z-1u)&&uv.y<=float(counts.w-1u)))return;
 uint x=min(uint(uv.x),counts.z-2u),z=min(uint(uv.y),counts.w-2u);
 uint k=z*counts.z+x;
 vec2 f=uv-vec2(x,z);
 float h=mix(mix(heights[k],heights[k+1u],f.x),mix(heights[k+counts.z],heights[k+counts.z+1u],f.x),f.y);
 float d=abs(p.y-h);
 float scale=sqrt(1.0+grid.w*grid.w);
 float lo=max(0.0,d/scale-error.x),hi=d+error.x;
 if(!(lo>=0.0&&hi>=lo&&hi<3.402823e38&&scale<3.402823e38))return;
 outputValues[i]=vec2(lo,hi);
)S";
inline std::string sdfHeightGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{float heights[];};
layout(std430,binding=1) writeonly buffer Output{vec2 outputValues[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel;vec4 grid;uvec4 counts;vec4 error;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+sdfHeightBody+"}";
}
inline std::string sdfHeightMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
struct Params{float4 originVoxel,grid;uint4 counts;float4 error;};
kernel void generateSdfHeight(const device float* heights [[buffer(0)]],
 device float2* outputValues [[buffer(1)]],constant Params& u [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel,grid=u.grid,error=u.error;uint4 counts=u.counts;
)S"))+sdfHeightBody+"}";
}
// Host validates buffer lengths, finite FP32 inputs, slope/error bounds,
// regional coverage and dispatch dimensions. Output is interval, not exact SDF.
}
