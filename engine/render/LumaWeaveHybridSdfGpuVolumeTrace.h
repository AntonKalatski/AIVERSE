#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfSignedSampling.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfVolumeGpuRay {float originMax[4],directionEpsilon[4];};
struct alignas(16) SdfVolumeGpuHit {float distanceValue[4];uint32_t status[4];};
struct alignas(16) SdfVolumeGpuTraceParams {
 float originVoxel[4],settings[4]; // scale, error, Lipschitz, reserved
 uint32_t counts[4]; // side, ray count, word offset, page flag
 uint32_t limits[4]; // iteration budget, word capacity
};
static_assert(sizeof(SdfVolumeGpuRay)==32);
static_assert(sizeof(SdfVolumeGpuHit)==32);
static_assert(sizeof(SdfVolumeGpuTraceParams)==64);
inline constexpr char sdfVolumeGpuTraceBody[]=R"S(
 if(i>=counts.y)return;
 Ray ray=rays[i];
 float t=0.0,v=0.0;uint status=0u,steps=0u;
 vec3 dir=ray.directionEpsilon.xyz;
 float len=length(dir);
 if(len>0.0&&len<3.402823e38&&ray.originMax.w>=0.0&&ray.originMax.w<3.402823e38&&ray.directionEpsilon.w>0.0){
 dir=dir/len;
 for(uint j=0u;j<limits.x;++j){
  steps=j+1u;
  vec3 p=(ray.originMax.xyz+dir*t-originVoxel.xyz)/originVoxel.w+1.0;
  uint n=counts.x;
  if(!(p.x>=0.0&&p.y>=0.0&&p.z>=0.0&&p.x<float(n-1u)&&p.y<float(n-1u)&&p.z<float(n-1u)))break;
  uvec3 b=uvec3(floor(p));vec3 f=p-vec3(b);
  float s[8];bool ok=true;
  for(uint k=0u;k<8u;++k){
   uint x=b.x+(k&1u),y=b.y+((k>>1u)&1u),z=b.z+((k>>2u)&1u);
   uint index=x+n*(y+n*z),w=counts.z+index/2u;
   if(w>=limits.y){ok=false;break;}
   if(!sdfDecodeSample(words[w],index%2u,counts.w,settings.x,s[k])){ok=false;break;}
  }
  if(!ok)break;
  v=sdfTrilinear(s[0],s[1],s[2],s[3],s[4],s[5],s[6],s[7],f);
  float step=sdfUnifiedSafeStep(v,settings.y,settings.z,counts.w);
  if(step<=ray.directionEpsilon.w){status=1u;break;}
  float exitDistance=3.402823e38;
  for(uint axis=0u;axis<3u;++axis){
   if(dir[axis]>0.0)exitDistance=min(exitDistance,(float(n-1u)-p[axis])*originVoxel.w/dir[axis]);
   else if(dir[axis]<0.0)exitDistance=min(exitDistance,-p[axis]*originVoxel.w/dir[axis]);
  }
  float advance=min(step,exitDistance);
  if(advance>ray.originMax.w-t){t=ray.originMax.w;status=2u;break;}
  if(!(advance>0.0&&t+advance>t))break;
  if(advance>=exitDistance){t+=advance;break;}
  t+=advance;
  if(j+1u==limits.x)status=3u;
 }
 }
 hits[i].distanceValue=vec4(t,v,0.0,0.0);
 hits[i].status=uvec4(status,steps,0u,0u);
)S";
inline std::string sdfVolumeGpuTraceGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Ray{vec4 originMax,directionEpsilon;};
struct Hit{vec4 distanceValue;uvec4 status;};
layout(std430,binding=0) readonly buffer Words{uint words[];};
layout(std430,binding=1) readonly buffer Rays{Ray rays[];};
layout(std430,binding=2) writeonly buffer Hits{Hit hits[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel,settings;uvec4 counts,limits;};
)S")+sdfUnifiedSampleGLSL()+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+sdfVolumeGpuTraceBody+"}";
}
inline std::string sdfVolumeGpuTraceMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Ray{float4 originMax,directionEpsilon;};
struct Hit{float4 distanceValue;uint4 status;};
struct Params{float4 originVoxel,settings;uint4 counts,limits;};
)S"))+sdfUnifiedSampleMetal()+AIVERSE_MSL_SOURCE(R"S(
#define vec3 float3
#define vec4 float4
#define uvec3 uint3
#define uvec4 uint4
kernel void traceVolume(const device uint* words [[buffer(0)]],const device Ray* rays [[buffer(1)]],device Hit* hits [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel,settings=u.settings;uint4 counts=u.counts,limits=u.limits;
)S")+sdfVolumeGpuTraceBody+"}";
}
// Reference single-brick kernel. Host validates page identity, parameters,
// sample range, conservative errors and ray budget before dispatch.
// Status: 0 unknown, 1 candidate, 2 miss, 3 budget exhausted.
}
