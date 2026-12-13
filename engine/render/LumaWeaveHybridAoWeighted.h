#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoRays.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAoEvidence {float distance[4];uint32_t validity[4];};
struct alignas(16) HybridAoWeightedResult {float visibility[4],bentNormal[4];};
static_assert(sizeof(HybridAoEvidence)==32);
static_assert(sizeof(HybridAoWeightedResult)==32);
inline constexpr char hybridAoWeightedBody[]=R"S(
 if(i>=counts.x)return;
 uvec4 range=ranges[i];Output o;o.visibility=vec4(1.0,0.0,0.0,1.0);o.bentNormal=vec4(0.0);
 if(range.y>0u&&range.y<=counts.z&&range.x<=counts.y&&range.y<=counts.y-range.x){
 float sum=0.0,sumLo=0.0,sumHi=0.0;uint known=0u;vec3 bent=vec3(0.0);
 for(uint j=0u;j<range.y;++j){
 uint k=range.x+j;Evidence e=evidence[k];Ray r=rays[k];
 float len=length(r.directionEpsilon.xyz),radius=r.originMax.w;
 if(e.validity.x!=1u||e.validity.w!=0u||!(len>0.0&&len<3.402823e38&&radius>0.0&&radius<=1e6))continue;
 float v=1.0,low=1.0,high=1.0;
 if(counts.w==1u){
  // Fractional evidence is never interpreted as an opaque hit distance.
  if(e.validity.y!=2u||e.validity.z!=1u||
     !(e.distance.y>=0.0&&e.distance.y<=e.distance.x&&e.distance.x<=e.distance.z&&
       e.distance.z<=1.0&&e.distance.w>=0.0&&e.distance.w<=1.0))continue;
  v=e.distance.x;low=e.distance.y;high=e.distance.z;
 }else{
  if(counts.w!=0u||e.validity.y>1u)continue;
  if(e.validity.y==1u){
   if(e.validity.z!=1u||!(e.distance.x>=0.0&&e.distance.x<=radius))continue;
   float t=e.distance.x/radius;v=t*t*(3.0-2.0*t);
  }
  low=v;high=v;
 }
 ++known;sum+=v;sumLo+=low;sumHi+=high;bent+=r.directionEpsilon.xyz*(v/len);
 }
 float inv=1.0/float(range.y);
 o.visibility=vec4(known>0u?sum/float(known):1.0,float(known)*inv,sumLo*inv,(sumHi+float(range.y-known))*inv);
 float len=length(bent);
 if(len>1e-6)o.bentNormal=vec4(bent/len,float(known)*inv);
 }
 outputs[i]=o;
)S";
inline std::string hybridAoWeightedGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Evidence{vec4 distance;uvec4 validity;};struct Ray{vec4 originMax,directionEpsilon;};struct Output{vec4 visibility,bentNormal;};
layout(std430,binding=0) readonly buffer A{Evidence evidence[];};
layout(std430,binding=1) readonly buffer B{Ray rays[];};
layout(std430,binding=2) readonly buffer C{uvec4 ranges[];};
layout(std430,binding=3) writeonly buffer D{Output outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoWeightedBody+"}";
}
inline std::string hybridAoWeightedMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Evidence{float4 distance;uint4 validity;};struct Ray{float4 originMax,directionEpsilon;};struct Output{float4 visibility,bentNormal;};
kernel void cs_main(const device Evidence* evidence [[buffer(0)]],const device Ray* rays [[buffer(1)]],const device uint4* ranges [[buffer(2)]],device Output* outputs [[buffer(3)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"))+hybridAoWeightedBody+"}";
}
inline gfx::ComputeHandle createHybridAoWeighted(gfx::Device& dev){
 if(!hybridAoComputeBackend(dev,4))return {};
 auto m=hybridAoWeightedMetal(),g=hybridAoWeightedGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Weighted AO and bent normal";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return createHybridAoPortableCompute(dev,d,15u,0u);
}
inline bool dispatchHybridAoWeighted(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer evidence,HybridLightingBuffer rays,HybridLightingBuffer ranges,HybridLightingBuffer output,const uint32_t (&counts)[4],uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!counts[0]||!counts[1]||!counts[2]||counts[2]>1024||counts[3]>1||counts[0]>budget/counts[2])return false;
 HybridLightingBuffer b[]={evidence,rays,ranges,output};uint64_t sizes[]={uint64_t(counts[1])*32,uint64_t(counts[1])*32,uint64_t(counts[0])*16,uint64_t(counts[0])*32};
 for(unsigned i=0;i<4;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<4;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(counts,sizeof counts);return dev.dispatchChecked(counts[0]);
}
// Dedicated evidence ABI: known, occluded or fractional mode (2),
// certified nearest distance or bounded visibility, conflict. Host must populate; not interchangeable with SDF evidence.
// Bent direction is a visibility-weighted cosine-sample estimate.
}
