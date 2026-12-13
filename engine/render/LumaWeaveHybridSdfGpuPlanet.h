#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfGpuGenerate.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfGpuPlanetParams {
 float originVoxel[4]; // planet-relative Cartesian brick origin, voxel
 float settings[4]; // base radius, minimum radius, angular slope, error
 uint32_t counts[4]; // brick side, samples, face width, reserved
};
static_assert(sizeof(SdfGpuPlanetParams)==48);
// Six contiguous square faces in SdfCubeFace order, radial offsets in metres.
// Host certifies full coverage, interpolation error, and FP32 radial precision.
inline constexpr char sdfPlanetBody[]=R"S(
 if(i>=counts.y)return;
 outputValues[i]=vec2(-1.0,-1.0);
 uint n=counts.x,w=counts.z;
 if(n<7u||n>35u||w<2u)return;
 vec3 p=originVoxel.xyz+(vec3(i%n,(i/n)%n,i/(n*n))-1.0)*originVoxel.w;
 float r=length(p);
 if(!(r>0.0&&r<3.402823e38))return;
 vec3 a=abs(p);uint face;vec2 uv;
 if(a.x>=a.y&&a.x>=a.z){
  face=p.x>=0.0?0u:1u;uv=vec2(p.x>=0.0?-p.z:p.z,p.y)/a.x;
 }else if(a.y>=a.z){
  face=p.y>=0.0?2u:3u;uv=vec2(p.x,p.y>=0.0?-p.z:p.z)/a.y;
 }else{
  face=p.z>=0.0?4u:5u;uv=vec2(p.z>=0.0?p.x:-p.x,p.y)/a.z;
 }
 uv=clamp((uv+1.0)*0.5,vec2(0.0),vec2(1.0))*float(w-1u);
 uint x=min(uint(uv.x),w-2u),y=min(uint(uv.y),w-2u);
 uint k=face*w*w+y*w+x;vec2 f=uv-vec2(x,y);
 float h=mix(mix(heights[k],heights[k+1u],f.x),mix(heights[k+w],heights[k+w+1u],f.x),f.y);
 float gap=abs((r-settings.x)-h);
 float scale=1.0+1.570796327*(settings.z/sqrt(r)/sqrt(settings.y));
 float lo=max(0.0,gap-settings.w)/scale,hi=gap+settings.w;
 if(!(lo>=0.0&&hi>=lo&&hi<3.402823e38&&scale<3.402823e38))return;
 outputValues[i]=vec2(lo,hi);
)S";
inline std::string sdfPlanetGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{float heights[];};
layout(std430,binding=1) writeonly buffer Output{vec2 outputValues[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel;vec4 settings;uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+sdfPlanetBody+"}";
}
inline std::string sdfPlanetMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
struct Params{float4 originVoxel,settings;uint4 counts;};
kernel void generateSdfPlanet(const device float* heights [[buffer(0)]],
 device float2* outputValues [[buffer(1)]],constant Params& u [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel,settings=u.settings;uint4 counts=u.counts;
)S"))+sdfPlanetBody+"}";
}
}
