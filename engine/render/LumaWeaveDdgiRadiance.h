#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include <string>
#include <cstdint>
namespace aiverse::render::hybrid {
// Per-ray surface input supplied by a spatial material/lighting provider.
// direct.rgb is incident irradiance already visibility weighted.
// albedo.w is provider confidence; emissive is outgoing linear HDR.
struct alignas(16) DdgiSurfaceLighting {
 float albedo[4]{},direct[4]{},emissive[4]{};
};
static_assert(sizeof(DdgiSurfaceLighting)==48);
struct alignas(16) DdgiRadianceUniforms {
 float sky[4]{},ground[4]{};
 uint32_t counts[4]{}; // ray count
};
static_assert(sizeof(DdgiRadianceUniforms)==48);
inline std::string ddgiRadianceSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V4 float4
#define V3 float3
#define FN static
)S"):R"S(#version 450
#define V4 vec4
#define V3 vec3
#define FN
)S")+R"S(
struct SurfaceLighting {V4 albedo,direct,emissive;};
FN V4 evaluateRadiance(V4 trace,V4 direction,SurfaceLighting s,V4 sky,V4 ground){
 if(trace.y==2.0){
  float t=clamp(direction.z*0.5+0.5,0.0,1.0);
  float c=clamp(mix(ground.w,sky.w,t),0.0,1.0);
  return V4(max(mix(ground.xyz,sky.xyz,t),V3(0.0))*c,c);
 }
 if(trace.y!=1.0||s.albedo.w<=0.0)return V4(0.0);
 float c=clamp(s.albedo.w,0.0,1.0);
 V3 l=clamp(s.albedo.xyz,V3(0.0),V3(1.0))*max(s.direct.xyz,V3(0.0))*0.318309886
      +max(s.emissive.xyz,V3(0.0));
 return V4(l*c,c);
}
)S"+(metal?AIVERSE_MSL_SOURCE(R"S(
struct U {float4 sky,ground;uint4 counts;};
kernel void ddgiRadiance(device const float4* rays [[buffer(0)]],
 device const float4* hits [[buffer(1)]],device const SurfaceLighting* surfaces [[buffer(2)]],
 device float4* output [[buffer(3)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=u.counts.x)return;
 output[i]=evaluateRadiance(hits[i*2u],rays[i*2u+1u],surfaces[i],u.sky,u.ground);
}
)S"):R"S(
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer Rays {vec4 rays[];};
layout(std430,binding=13) readonly buffer Hits {vec4 hits[];};
layout(std430,binding=14) readonly buffer Surfaces {SurfaceLighting surfaces[];};
layout(std430,binding=15) writeonly buffer Output {vec4 outputRadiance[];};
layout(std140,binding=16) uniform U {vec4 sky,ground;uvec4 counts;} u;
void main(){uint i=gl_GlobalInvocationID.x;if(i>=u.counts.x)return;
 outputRadiance[i]=evaluateRadiance(hits[i*2u],rays[i*2u+1u],surfaces[i],u.sky,u.ground);}
)S");
}
}
