#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfTraceSurfacePipeline.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfLightingEvidence {
 float distanceNormal[4];
 uint32_t validity[4]; // visibility known, occluded, normal valid, bracket valid
};
static_assert(sizeof(SdfLightingEvidence)==32);
inline constexpr char sdfLightingResolveBody[]=R"S(
 if(i>=count)return;
 Hit h=hits[i];uint flags=h.status.z;
 bool bracket=h.status.x==1u&&(flags&1u)!=0u;
 bool refined=bracket&&(flags&2u)!=0u;
 bool miss=h.status.x==2u;
 bool normal=refined&&(flags&4u)!=0u;
 // A bracket proves an intersection, not necessarily the nearest one.
 evidence[i].distanceNormal=vec4(h.distanceValue.x,normal?h.distanceValue.yzw:vec3(0.0));
 evidence[i].validity=uvec4((miss||bracket)?1u:0u,bracket?1u:0u,normal?1u:0u,bracket?1u:0u);
)S";
inline std::string sdfLightingResolveGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Hit{vec4 distanceValue;uvec4 status;};
struct Evidence{vec4 distanceNormal;uvec4 validity;};
layout(std430,binding=0) readonly buffer Hits{Hit hits[];};
layout(std430,binding=1) writeonly buffer Output{Evidence evidence[];};
layout(std140,binding=8) uniform Params{uint count;uint pad0,pad1,pad2;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+sdfLightingResolveBody+"}";
}
inline std::string sdfLightingResolveMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Hit{float4 distanceValue;uint4 status;};
struct Evidence{float4 distanceNormal;uint4 validity;};
kernel void resolveLighting(const device Hit* hits [[buffer(0)]],device Evidence* evidence [[buffer(1)]],constant uint4& params [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=params.x;
)S"))+sdfLightingResolveBody+"}";
}
// Only consume completed refined hits. Unknown evidence must fall back,
// never imply visibility. Bracket evidence is usable for binary occlusion,
// not certified nearest-hit radiance or material lookup.
}
