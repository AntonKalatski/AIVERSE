#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfLightingResolve.h"
namespace aiverse::render::hybrid {
// All inputs refer to the same ray, world, view and frame.
// Radiance is linear HDR, alpha is confidence in [0,1].
struct alignas(16) HybridLightingInput {
 float screenRadiance[4],cacheRadiance[4],environmentRadiance[4];
 uint32_t screenVisibility[4]; // known, occluded, nearest radiance certified, reserved
};
struct alignas(16) HybridLightingOutput {
 float radiance[4];
 uint32_t visibility[4]; // known, occluded, radiance source, conflict
};
static_assert(sizeof(HybridLightingInput)==64);
static_assert(sizeof(HybridLightingOutput)==32);
inline constexpr char hybridLightingResolveMath[]=R"S(
bool validRadiance(vec4 r){
 return r.x>=0.0&&r.y>=0.0&&r.z>=0.0&&r.x<3.402823e38&&r.y<3.402823e38&&r.z<3.402823e38&&r.w>0.0&&r.w<=1.0;
}
void resolveHybrid(LightingInput a,Evidence b,OUT_RESULT result){
 bool sk=a.screenVisibility.x==1u,dk=b.validity.x==1u;
 bool so=a.screenVisibility.y==1u,doo=b.validity.y==1u;
 bool conflict=sk&&dk&&so!=doo;
 bool known=(sk||dk)&&!conflict;
 bool blocked=known&&(sk?so:doo);
 vec4 r=vec4(0.0);uint source=0u;
 if(!conflict&&sk&&so&&a.screenVisibility.z==1u&&validRadiance(a.screenRadiance)){
  r=a.screenRadiance;source=1u;
 }else if(validRadiance(a.cacheRadiance)){r=a.cacheRadiance;source=2u;}
 else if(known&&!blocked&&validRadiance(a.environmentRadiance)){r=a.environmentRadiance;source=3u;}
 result.radiance=r;result.visibility=uvec4(known?1u:0u,blocked?1u:0u,source,conflict?1u:0u);
}
)S";
inline std::string hybridLightingResolveGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct LightingInput{vec4 screenRadiance,cacheRadiance,environmentRadiance;uvec4 screenVisibility;};
struct Evidence{vec4 distanceNormal;uvec4 validity;};
struct Result{vec4 radiance;uvec4 visibility;};
layout(std430,binding=0) readonly buffer Inputs{LightingInput inputs[];};
layout(std430,binding=1) readonly buffer Sdf{Evidence evidence[];};
layout(std430,binding=2) writeonly buffer Outputs{Result outputs[];};
layout(std140,binding=8) uniform Params{uint count;uint p0,p1,p2;};
#define OUT_RESULT out Result
)S")+hybridLightingResolveMath+R"S(
void main(){uint i=gl_GlobalInvocationID.x;if(i>=count)return;Result r;resolveHybrid(inputs[i],evidence[i],r);outputs[i]=r;}
)S";
}
inline std::string hybridLightingResolveMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct LightingInput{float4 screenRadiance,cacheRadiance,environmentRadiance;uint4 screenVisibility;};
struct Evidence{float4 distanceNormal;uint4 validity;};
struct Result{float4 radiance;uint4 visibility;};
#define OUT_RESULT thread Result&
)S"))+hybridLightingResolveMath+AIVERSE_MSL_SOURCE(R"S(
kernel void resolveHybridLighting(const device LightingInput* inputs [[buffer(0)]],const device Evidence* evidence [[buffer(1)]],device Result* outputs [[buffer(2)]],constant uint4& params [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=params.x)return;Result r;resolveHybrid(inputs[i],evidence[i],r);outputs[i]=r;
}
)S");
}
}
