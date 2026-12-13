#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include <string>
#include <cstdint>
namespace aiverse::render::hybrid {
// Dense output must be cleared before scatter. Zero means no SDF result.
// Two float4 records per pixel: distance/status/LOD/iterations and grid normal.
// Screen hits remain in the original texture; never reinterpret UV as distance.
inline std::string hybridHitScatterSource(bool metal){
 if(metal)return AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct Result {float4 trace,normal;uint4 source;};
kernel void hybridHitScatter(device const Result* hits [[buffer(0)]],
 device const uint* count [[buffer(1)]],device float4* dense [[buffer(2)]],
 constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=min(count[0],u.x))return;
 Result h=hits[i];uint p=h.source.x;
 if(p>=u.y)return;
 dense[p*2u]=h.trace;dense[p*2u+1u]=h.normal;
}
)S");
 return R"S(#version 450
layout(local_size_x=64) in;
struct Result {vec4 trace,normal;uvec4 source;};
layout(std430,binding=12) readonly buffer Hits {Result hits[];};
layout(std430,binding=13) readonly buffer Count {uint count;};
layout(std430,binding=14) writeonly buffer Dense {vec4 dense[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=min(count,u.x))return;
 Result h=hits[i];uint p=h.source.x;if(p>=u.y)return;
 dense[p*2u]=h.trace;dense[p*2u+1u]=h.normal;
}
)S";
}
inline std::string hybridHitClearSource(bool metal){
 if(metal)return AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
kernel void hybridHitClear(device float4* dense [[buffer(0)]],constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=u.x)return;dense[i*2u]=float4(0);dense[i*2u+1u]=float4(0);
}
)S");
 return R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=12) writeonly buffer Dense {vec4 dense[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;if(i>=u.x)return;dense[i*2u]=vec4(0);dense[i*2u+1u]=vec4(0);}
)S";
}
}
