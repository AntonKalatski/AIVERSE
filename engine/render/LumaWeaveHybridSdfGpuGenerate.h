#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfTriangle.h"
#include <cstdint>
#include <string>
namespace aiverse::render::hybrid {
struct alignas(16) SdfGpuTriangle {float a[4],b[4],c[4];};
struct alignas(16) SdfGpuGenerateParams {float originVoxel[4];uint32_t counts[4];};
static_assert(sizeof(SdfGpuTriangle)==48);
static_assert(sizeof(SdfGpuGenerateParams)==32);
inline constexpr char sdfGenerateMath[]=R"S(
float segment2(vec3 p,vec3 a,vec3 b){
 vec3 d=b-a;float l=dot(d,d);
 float t=l>0.0?clamp(dot(p-a,d)/l,0.0,1.0):0.0;
 vec3 q=p-a-d*t;return dot(q,q);
}
float triangle2(vec3 p,vec3 a,vec3 b,vec3 c){
 vec3 ab=b-a,ac=c-a,ap=p-a,n=cross(ab,ac);
 float nn=dot(n,n);
 float best=min(segment2(p,a,b),min(segment2(p,b,c),segment2(p,c,a)));
 if(nn>0.0){
  float plane=dot(ap,n);vec3 q=ap-n*(plane/nn);
  float u=dot(cross(q,ac),n)/nn,v=dot(cross(ab,q),n)/nn;
  if(u>=0.0&&v>=0.0&&u+v<=1.0)best=min(best,plane*plane/nn);
 }
 return best;
}
)S";
inline constexpr char sdfGenerateBody[]=R"S(
 uint n=counts.x;
 if(i>=counts.y||n==0u)return;
 uint x=i%n,y=(i/n)%n,z=i/(n*n);
 vec3 p=originVoxel.xyz+(vec3(x,y,z)-1.0)*originVoxel.w;
 float best=3.402823e38;
 for(uint j=0u;j<counts.z;++j){
  best=min(best,triangle2(p,triangles[j].a.xyz,triangles[j].b.xyz,triangles[j].c.xyz));
 }
 outputValues[i]=sqrt(best);
)S";
inline std::string sdfGenerateGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Triangle{vec4 a;vec4 b;vec4 c;};
layout(std430,binding=0) readonly buffer Input{Triangle triangles[];};
layout(std430,binding=1) writeonly buffer Output{float outputValues[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel;uvec4 counts;};
)S")+sdfGenerateMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+sdfGenerateBody+"}";
}
inline std::string sdfGenerateMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
struct Triangle{float4 a,b,c;};
struct Params{float4 originVoxel;uint4 counts;};
)S"))+sdfGenerateMath+AIVERSE_MSL_SOURCE(R"S(
kernel void generateSdf(const device Triangle* triangles [[buffer(0)]],
 device float* outputValues [[buffer(1)]],constant Params& u [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel;uint4 counts=u.counts;
)S")+sdfGenerateBody+"}";
}
// Reference kernel uses exhaustive triangles, not BVH. Host must bound work,
// validate finite brick-local inputs and supply conservative FP32 error.
inline bool validSdfGpuWork(uint32_t side,uint32_t triangles,uint64_t maxEvaluations){
 return side>=7&&side<=35&&triangles&&uint64_t(side)*side*side<=maxEvaluations/triangles;
}
}
