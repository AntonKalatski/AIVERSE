#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridLightingDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAttributionHit {float distanceBary[4];uint32_t status[4];};
static_assert(sizeof(HybridAttributionHit)==32);
inline constexpr char hybridAttributionBvhBody[]=R"S(
 if(i>=counts.x)return;
 Hit result;result.distanceBary=vec4(0.0);result.status=uvec4(0u);hits[i]=result;
 Ray r=rays[i];float len=length(r.directionEpsilon.xyz);
 if(!(len>0.0&&len<3.402823e38&&r.originMax.w>0.0&&r.originMax.w<3.402823e38))return;
 vec3 o=r.originMax.xyz,d=r.directionEpsilon.xyz/len;
 float best=r.originMax.w,second=3.402823e38;uint winner=0xffffffffu;
 uint stack[64];stack[0]=0u;uint top=1u,visits=0u;
 while(top>0u){
  if(visits++>=counts.w)return;
  uint id=stack[--top];if(id>=counts.z)return;
  Node node=nodes[id];float lo=0.0,hi=r.originMax.w;bool overlap=true;
  for(uint k=0u;k<3u;++k){
   if(!(node.lo[k]<=node.hi[k]))return;
   if(d[k]==0.0){if(o[k]<node.lo[k]||o[k]>node.hi[k])overlap=false;}
   else{float a=(node.lo[k]-o[k])/d[k],b=(node.hi[k]-o[k])/d[k];lo=max(lo,min(a,b));hi=min(hi,max(a,b));}
  }
  if(!overlap||lo>hi)continue;
  uint first=node.links.x,n=node.links.y;
  if(n==0u){if(top>62u||node.links.z>=counts.z||node.links.w>=counts.z)return;stack[top++]=node.links.z;stack[top++]=node.links.w;continue;}
  if(n>8u||first>=counts.y||n>counts.y-first)return;
  for(uint j=first;j<first+n;++j){
   Triangle t=triangles[j];vec3 a=t.b.xyz-t.a.xyz,b=t.c.xyz-t.a.xyz,h=cross(d,b);
   float det=dot(a,h);if(det==0.0)continue;
   vec3 s=o-t.a.xyz,q=cross(s,a);
   float u=dot(s,h)/det,v=dot(d,q)/det,z=dot(b,q)/det;
   if(!(abs(u)<3.402823e38&&abs(v)<3.402823e38&&abs(z)<3.402823e38))return;
   if(u<0.0||v<0.0||u+v>1.0||z<=0.0||z>r.originMax.w)continue;
   if(winner!=0xffffffffu&&z>=best){second=min(second,z);continue;}
   if(winner!=0xffffffffu)second=best;
   best=z;winner=j;result.distanceBary=vec4(z,u,v,0.0);
  }
 }
 if(winner!=0xffffffffu){result.status=uvec4(1u,winner,0u,0u);result.distanceBary.w=second-best;hits[i]=result;}
)S";
inline std::string hybridAttributionBvhGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};struct Node{vec4 lo,hi;uvec4 links;};
struct Ray{vec4 originMax,directionEpsilon;};struct Hit{vec4 distanceBary;uvec4 status;};
layout(std430,binding=0) readonly buffer A{Triangle triangles[];};
layout(std430,binding=1) readonly buffer B{Node nodes[];};
layout(std430,binding=2) readonly buffer C{Ray rays[];};
layout(std430,binding=3) writeonly buffer D{Hit hits[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAttributionBvhBody+"}";
}
inline std::string hybridAttributionBvhMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Triangle{float4 a,b,c;};struct Node{float4 lo,hi;uint4 links;};
struct Ray{float4 originMax,directionEpsilon;};struct Hit{float4 distanceBary;uint4 status;};
kernel void attributeBvh(const device Triangle* triangles [[buffer(0)]],const device Node* nodes [[buffer(1)]],const device Ray* rays [[buffer(2)]],device Hit* hits [[buffer(3)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"))+hybridAttributionBvhBody+"}";
}
inline gfx::ComputeHandle createHybridAttributionBvh(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridAttributionBvhMetal(),g=hybridAttributionBvhGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Surface BVH attribution";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridAttributionBvh(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer triangles,HybridLightingBuffer nodes,HybridLightingBuffer rays,HybridLightingBuffer hits,const uint32_t (&counts)[4],uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!counts[0]||!counts[1]||!counts[2]||!counts[3]||counts[0]>budget/8/counts[3])return false;
 HybridLightingBuffer b[]={triangles,nodes,rays,hits};uint64_t required[]={uint64_t(counts[1])*48,uint64_t(counts[2])*48,uint64_t(counts[0])*32,uint64_t(counts[0])*32};
 for(unsigned i=0;i<4;++i){if(!b[i].handle.valid()||b[i].bytes<required[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<4;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(counts,sizeof counts);return dev.dispatchChecked(counts[0]);
}
// Candidate only: status.x=1, status.y=packed triangle index. Zero is
// unknown, including exhausted traversal. Host certifies bounds, topology,
// numerical error and nearest hit before material attribution.
}
