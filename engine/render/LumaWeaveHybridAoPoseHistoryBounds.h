#ifndef AIVERSE_ENGINE_RENDER_LUMAWEAVE_HYBRID_AO_POSE_HISTORY_BOUNDS_H_INCLUDED
#define AIVERSE_ENGINE_RENDER_LUMAWEAVE_HYBRID_AO_POSE_HISTORY_BOUNDS_H_INCLUDED
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "HybridAoReactiveHistory.h"
#include "LumaWeaveHybridAoOwner.h"
#include "LumaWeaveHybridAoComputeBackend.h"
#include <algorithm>
#include <array>
#include <string>

namespace aiverse::render::hybrid {
// Borrowed exact current TLAS. Never store this packet in a history slot:
// the node arena may be refit/recycled after the current view fence.
struct HybridAoPoseHistoryInput {
 HybridLightingBuffer nodes{};
 uint32_t nodeCount{};
 std::array<float,3> origin{};
 HybridAoReactiveGpuNodes packet{};
 bool matches(const HybridAoReactiveHistory& proof,uint64_t fence)const noexcept{
  if(!nodes.handle.valid()||nodeCount>nodes.bytes/48||
     !packet.matches(proof,fence,nodeCount))return false;
  for(float v:origin)if(!std::isfinite(v)||std::abs(v)>1e6f)return false;
  return true;
 }
};
struct alignas(16) HybridAoPoseHistoryParams {
 uint32_t counts[4]{}; // actual pose count, node extent, history trailer index, reserved
 float originHalo[4]{};
 uint32_t leaves[kHybridAoReactivePoseSources]{};
};
static_assert(kHybridAoReactivePoseSources==128&&sizeof(HybridAoPoseHistoryParams)==544);
// A single invocation partitions actual conservative TLAS leaf AABBs,
// not approximate skin/morph CPU bounds. Each of four 80-byte trailers
// stores a spatial union. Empty=0, valid=1, invalid=-1. Any invalid
// trailer rejects ALL temporal reuse but does not modify current evidence.
// Both shaders use the same fixed group count and history record ABI.
static_assert(kHybridAoPoseHistoryBoxes==4);
inline constexpr char hybridAoPoseHistoryBody[]=R"S(
 if(i!=0u)return;
 History h;
 h.ao.visibility=vec4(0.0);h.ao.bentNormal=vec4(0.0);
 h.positionAge=vec4(0.0,0.0,0.0,-1.0);h.normal=vec4(0.0);h.identity=uvec4(0u);
 // Seed every record invalid first: an early return cannot leave stale
 // occupied support or silently omit any submitted leaf.
 for(uint k=0u;k<4u;++k)history[counts.z+k]=h;
 if(counts.x>128u)return;
 vec3 centerLo=vec3(1e6),centerHi=vec3(-1e6);
 for(uint j=0u;j<counts.x;++j){
  uint address=LEAF(j);if(address>=counts.y)return;
  Node b=nodes[address];
  if(b.links.y!=0xffffffffu||b.links.z>=counts.y)return;
  for(uint k=0u;k<3u;++k)
   if(!(b.lo[k]<=b.hi[k]&&abs(b.lo[k])<=1e6&&abs(b.hi[k])<=1e6))return;
  vec3 center=b.lo.xyz*0.5+b.hi.xyz*0.5;
  centerLo=min(centerLo,center);centerHi=max(centerHi,center);
 }
 // Small sets keep one box per primitive. Larger sets are assigned by
 // centroid along the longest centroid axis, irrespective of draw order.
 // Membership affects conservatism only: each entire leaf AABB is kept.
 vec3 span=centerHi-centerLo;
 uint axis=span.y>span.x?1u:0u;
 if(span.z>span[axis])axis=2u;
 vec3 binLo[4],binHi[4];uint occupied[4];
 for(uint k=0u;k<4u;++k){
  binLo[k]=vec3(1e6);binHi[k]=vec3(-1e6);occupied[k]=0u;
 }
 for(uint j=0u;j<counts.x;++j){
  Node b=nodes[LEAF(j)];
  uint bucket=0u;
  if(counts.x<=4u)bucket=j;
  else if(span[axis]>0.0){
   float center=b.lo[axis]*0.5+b.hi[axis]*0.5;
   float t=clamp((center-centerLo[axis])/span[axis],0.0,1.0);
   bucket=min(uint(t*4.0),3u);
  }
  binLo[bucket]=min(binLo[bucket],b.lo.xyz);
  binHi[bucket]=max(binHi[bucket],b.hi.xyz);
  occupied[bucket]=1u;
 }
 // Host halo includes AO range, certified numerical errors and a
 // one-metre conservative float boundary slack. Bounds are converted
 // from the exact published regional origin to receiver world space.
 for(uint k=0u;k<4u;++k){
  h.positionAge=vec4(0.0);h.normal=vec4(0.0);
  if(occupied[k]!=0u){
   vec3 lo=binLo[k]+originHalo.xyz-vec3(originHalo.w);
   vec3 hi=binHi[k]+originHalo.xyz+vec3(originHalo.w);
   for(uint c=0u;c<3u;++c)
    if(!(lo[c]<=hi[c]&&abs(lo[c])<=2000000.0&&abs(hi[c])<=2000000.0))return;
   h.positionAge=vec4(lo,1.0);h.normal=vec4(hi,1.0);
  }
  history[counts.z+k]=h;
 }
)S";
inline constexpr char hybridAoPoseHistoryTypes[]=R"S(
struct Node{vec4 lo,hi;uvec4 links;};
struct Ao{vec4 visibility,bentNormal;};
struct History{Ao ao;vec4 positionAge,normal;uvec4 identity;};
)S";
inline std::string hybridAoPoseHistoryGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
)S")+hybridAoPoseHistoryTypes+R"S(
layout(std430,binding=0) readonly buffer N{Node nodes[];};
layout(std430,binding=1) writeonly buffer H{History history[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 originHalo;uvec4 leaves[32];};
#define LEAF(j) leaves[(j)/4u][(j)%4u]
void main(){uint i=gl_GlobalInvocationID.x;
)S"+hybridAoPoseHistoryBody+"}";
}
inline std::string hybridAoPoseHistoryMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
)S"))+hybridAoPoseHistoryTypes+AIVERSE_MSL_SOURCE(R"S(
struct Params{uint4 counts;float4 originHalo;uint4 leaves[32];};
#define LEAF(j) u.leaves[(j)/4u][(j)%4u]
kernel void cs_main(const device Node* nodes [[buffer(0)]],device History* history [[buffer(1)]],
 constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=u.counts;float4 originHalo=u.originHalo;
)S")+hybridAoPoseHistoryBody+"}";
}
inline gfx::ComputeHandle createHybridAoPoseHistoryBounds(gfx::Device& d){
 if(!hybridAoComputeBackend(d,2))return {};
 const auto g=hybridAoPoseHistoryGLSL(),m=hybridAoPoseHistoryMetal();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Hybrid AO exact posed history bounds";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;
 return createHybridAoPortableCompute(d,desc,3u);
}
inline bool encodeHybridAoPoseHistoryBounds(gfx::Device& d,gfx::ComputeHandle pipeline,
 const HybridAoPoseHistoryInput& in,const HybridAoReactiveHistory& proof,
 HybridLightingBuffer target,uint32_t pixels){
 const auto fence=d.gpuSubmissionFence();
 if(!pipeline.valid()||!d.gpuHealthy()||!fence||fence<=d.gpuCompletedFence()||
    !in.matches(proof,fence)||!pixels||pixels>UINT32_MAX/80||
    !target.handle.valid()||target.handle.id==in.nodes.handle.id||
    (uint64_t(pixels)+kHybridAoPoseHistoryBoxes)>target.bytes/80)return false;
 gfx::BufferInfo nodes{},dst{};
 if(!d.bufferInfo(in.nodes.handle,nodes)||!d.bufferInfo(target.handle,dst)||
    in.nodeCount>nodes.logicalBytes/48||(uint64_t(pixels)+kHybridAoPoseHistoryBoxes)>dst.logicalBytes/80)return false;
 HybridAoPoseHistoryParams u{};
 u.counts[0]=in.packet.count;u.counts[1]=in.nodeCount;u.counts[2]=pixels;
 std::copy(in.origin.begin(),in.origin.end(),u.originHalo);u.originHalo[3]=proof.halo;
 std::copy_n(in.packet.leaves.begin(),in.packet.count,u.leaves);
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 d.setComputeBuffer(0,in.nodes.handle);d.setComputeBuffer(1,target.handle);
 d.setComputeUniforms(&u,sizeof u);
 return d.dispatchChecked(1);
}
}
#endif
