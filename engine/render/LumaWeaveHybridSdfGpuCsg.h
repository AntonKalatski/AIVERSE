#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfCavernProvider.h"
#include "LumaWeaveHybridSdfHeightDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfGpuVolume {float a[4],b[4];uint32_t mode[4];};
struct alignas(16) SdfGpuCsgParams {float originVoxel[4];uint32_t counts[4];float settings[4];};
static_assert(sizeof(SdfGpuVolume)==48);
static_assert(sizeof(SdfGpuCsgParams)==48);
// a.w radius, b.w certified error; mode.x primitive, mode.y operation.
// Base and output intervals use lo>hi as unknown sentinel.
inline constexpr char sdfGpuCsgBody[]=R"S(
 if(i>=counts.y)return;
 outputValues[i]=vec2(1.0,-1.0);
 uint n=counts.x;
 vec3 p=originVoxel.xyz+(vec3(i%n,(i/n)%n,i/(n*n))-1.0)*originVoxel.w;
 vec2 v=base[i];
 if(!(v.x<=v.y&&abs(v.x)<3.402823e38&&abs(v.y)<3.402823e38))return;
 for(uint j=0u;j<counts.z;++j){
  Volume e=volumes[j];vec3 q=p-e.a.xyz;float d;
  if(e.mode.x==0u)d=length(q)-e.a.w;
  else if(e.mode.x==1u){
   vec3 t=abs(q)-e.b.xyz;
   d=length(max(t,vec3(0.0)))+min(max(t.x,max(t.y,t.z)),0.0);
  }else if(e.mode.x==2u){
   vec3 axis=e.b.xyz-e.a.xyz;float l=dot(axis,axis);
   d=length(q-axis*(l>0.0?clamp(dot(q,axis)/l,0.0,1.0):0.0))-e.a.w;
  }else return;
  float err=e.b.w+settings.x;
  vec2 b=vec2(d-err,d+err);
  if(!(b.x<=b.y&&abs(b.x)<3.402823e38&&abs(b.y)<3.402823e38))return;
  if(e.mode.y==0u)v=min(v,b);
  else if(e.mode.y==1u)v=max(v,b);
  else if(e.mode.y==2u)v=max(v,vec2(-b.y,-b.x));
  else return;
 }
 outputValues[i]=clamp(v,vec2(-settings.y),vec2(settings.y));
)S";
inline std::string sdfGpuCsgGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Volume{vec4 a,b;uvec4 mode;};
layout(std430,binding=0) readonly buffer Base{vec2 base[];};
layout(std430,binding=1) readonly buffer Volumes{Volume volumes[];};
layout(std430,binding=2) writeonly buffer Output{vec2 outputValues[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel;uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+sdfGpuCsgBody+"}";
}
inline std::string sdfGpuCsgMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
struct Volume{float4 a,b;uint4 mode;};
struct Params{float4 originVoxel;uint4 counts;float4 settings;};
kernel void generateCsg(const device float2* base [[buffer(0)]],const device Volume* volumes [[buffer(1)]],device float2* outputValues [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel,settings=u.settings;uint4 counts=u.counts;
)S"))+sdfGpuCsgBody+"}";
}
inline gfx::ComputeHandle createSdfGpuCsgPipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=sdfGpuCsgMetal(),g=sdfGpuCsgGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Signed volumetric CSG";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;
 return dev.createCompute(d);
}
inline bool dispatchSdfGpuCsg(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle base,uint64_t baseBytes,gfx::BufferHandle volumes,uint64_t volumeBytes,
 gfx::BufferHandle output,uint64_t outputBytes,const SdfGpuCsgParams& u,uint64_t budget){
 uint64_t n=u.counts[0],count=u.counts[1],edits=u.counts[2];
 if(!p.valid()||!dev.supportsCompute()||!dev.gpuHealthy()||
 !base.valid()||!volumes.valid()||!output.valid()||base.id==volumes.id||base.id==output.id||volumes.id==output.id||
 n<7||n>35||n*n*n!=count||count>baseBytes/8||count>outputBytes/8||
 edits>volumeBytes/sizeof(SdfGpuVolume)||count>budget||edits>budget/count)return false;
 for(float f:u.originVoxel)if(!std::isfinite(f))return false;
 for(float f:u.settings)if(!std::isfinite(f))return false;
 if(u.originVoxel[3]<=0||u.settings[0]<0||u.settings[1]<=0)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,base);dev.setComputeBuffer(1,volumes);dev.setComputeBuffer(2,output);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(count));
}
}
