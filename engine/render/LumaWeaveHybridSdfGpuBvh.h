#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfBvh.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfGpuBvhParams {
 float originVoxel[4];uint32_t counts[4];uint32_t limits[4];
};
static_assert(sizeof(SdfGpuBvhParams)==48);
inline constexpr char sdfBvhMath[]=R"S(
float boxDistance2(vec3 p,Node n){
 vec3 d=max(max(n.lo.xyz-p,p-n.hi.xyz),vec3(0.0));return dot(d,d);
}
)S";
inline constexpr char sdfBvhBody[]=R"S(
 uint n=counts.x;
 if(i>=counts.y||n==0u)return;
 outputValues[i]=-1.0;
 if(counts.z==0u||counts.w==0u)return;
 vec3 p=originVoxel.xyz+(vec3(i%n,(i/n)%n,i/(n*n))-1.0)*originVoxel.w;
 uint stack[64];stack[0]=0u;uint top=1u,visits=0u;
 float best=3.402823e38;
 while(top>0u){
  if(visits++>=limits.x)return;
  uint id=stack[--top];if(id>=counts.w)return;
  Node node=nodes[id];
  if(boxDistance2(p,node)>best)continue;
  uint first=node.links.x,count=node.links.y;
  if(count!=0u){
   if(first>=counts.z||count>counts.z-first||count>8u)return;
   for(uint j=first;j<first+count;++j){
    float d=triangle2(p,triangles[j].a.xyz,triangles[j].b.xyz,triangles[j].c.xyz);
    if(!(d>=0.0&&d<3.402823e38))return;
    best=min(best,d);
   }
  }else{
   uint a=node.links.z,b=node.links.w;
   if(a>=counts.w||b>=counts.w||top>62u)return;
   bool nearA=boxDistance2(p,nodes[a])<=boxDistance2(p,nodes[b]);
   stack[top++]=nearA?b:a;stack[top++]=nearA?a:b;
  }
 }
 if(best<3.402823e38){
  float radius=FLOATBITS(limits.y);
  outputValues[i]=radius>0.0?min(sqrt(best),radius):sqrt(best);
 }
)S";
inline std::string sdfBvhGenerateGLSL(){
 return std::string(R"S(#version 450
#define FLOATBITS(x) uintBitsToFloat(x)
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};
struct Node{vec4 lo,hi;uvec4 links;};
layout(std430,binding=0) readonly buffer Triangles{Triangle triangles[];};
layout(std430,binding=1) writeonly buffer Output{float outputValues[];};
layout(std430,binding=2) readonly buffer Nodes{Node nodes[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel;uvec4 counts;uvec4 limits;};
)S")+sdfGenerateMath+sdfBvhMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+sdfBvhBody+"}";
}
inline std::string sdfBvhGenerateMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define FLOATBITS(x) as_type<float>(x)
struct Triangle{float4 a,b,c;};
struct Node{float4 lo,hi;uint4 links;};
struct Params{float4 originVoxel;uint4 counts,limits;};
)S"))+sdfGenerateMath+sdfBvhMath+AIVERSE_MSL_SOURCE(R"S(
kernel void generateSdfBvh(const device Triangle* triangles [[buffer(0)]],
 device float* outputValues [[buffer(1)]],const device Node* nodes [[buffer(2)]],
 constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel;uint4 counts=u.counts,limits=u.limits;
)S")+sdfBvhBody+"}";
}
// Negative output is unknown, never a signed interior distance.
// Host validates buffer extents and supplies arithmetic error bounds.
inline bool validSdfBvhWork(uint32_t side,uint32_t visits,uint64_t budget){
 return side>=7&&side<=35&&visits&&uint64_t(side)*side*side<=budget/visits;
}
}
