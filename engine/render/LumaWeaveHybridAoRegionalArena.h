#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoGpuBuild.h"
#include <array>
#include <optional>
#include <span>
#include <vector>

namespace aiverse::render::hybrid {
struct HybridAoArenaRange {
 uint32_t first{},count{};
 bool valid()const{return count!=0;}
 uint64_t end()const{return uint64_t(first)+count;}
 bool operator==(const HybridAoArenaRange&)const=default;
};
// Bounded, coalescing first-fit allocator. The owner releases only completed
// ranges; the allocator itself knows nothing about GPU fences.
template<size_t MaxFree=4097>class HybridAoArenaRanges {
 std::array<HybridAoArenaRange,MaxFree> free_{};
 size_t size_{};
 uint32_t capacity_{};
public:
 void reset(uint32_t capacity){
  capacity_=capacity;size_=capacity?1:0;
  if(size_)free_[0]={0,capacity};
 }
 uint32_t capacity()const{return capacity_;}
 uint64_t available()const{uint64_t n=0;for(size_t i=0;i<size_;++i)n+=free_[i].count;return n;}
 size_t freeRanges()const{return size_;}
 std::optional<HybridAoArenaRange> allocate(uint32_t count){
  if(!count)return std::nullopt;
  for(size_t i=0;i<size_;++i)if(free_[i].count>=count){
   HybridAoArenaRange out{free_[i].first,count};
   free_[i].first+=count;free_[i].count-=count;
   if(!free_[i].count){for(size_t j=i+1;j<size_;++j)free_[j-1]=free_[j];--size_;}
   return out;
  }
  return std::nullopt;
 }
 bool release(HybridAoArenaRange r){
  if(!r.valid()||r.end()>capacity_)return false;
  size_t i=0;while(i<size_&&free_[i].first<r.first)++i;
  if((i&&free_[i-1].end()>r.first)||(i<size_&&r.end()>free_[i].first))return false;
  const bool left=i&&free_[i-1].end()==r.first;
  const bool right=i<size_&&r.end()==free_[i].first;
  if(left&&right){
   free_[i-1].count+=r.count+free_[i].count;
   for(size_t j=i+1;j<size_;++j)free_[j-1]=free_[j];--size_;
  }else if(left)free_[i-1].count+=r.count;
  else if(right){free_[i].first=r.first;free_[i].count+=r.count;}
  else{
   if(size_==MaxFree)return false;
   for(size_t j=size_;j>i;--j)free_[j]=free_[j-1];
   free_[i]=r;++size_;
  }
  return true;
 }
};

struct alignas(16) HybridAoGpuTopLink {
 uint32_t dst{},left{},right{},reserved{};
};
static_assert(sizeof(HybridAoGpuTopLink)==16);
struct HybridAoGpuTopLevel {uint32_t first{},count{};};
struct HybridAoGpuTopPlan {
 std::vector<HybridAoGpuTopLink> links;
 std::vector<HybridAoGpuTopLevel> levels;
 uint32_t root{};
};
// CPU plans only the connections between BLAS roots. The actual bounds are
// reduced on GPU. Odd levels carry the unpaired root, never duplicate it.
// All child addresses are absolute arena indices, shared with the BLAS ABI.
inline std::optional<HybridAoGpuTopPlan> hybridAoGpuTopPlan(
 std::span<const uint32_t> roots,HybridAoArenaRange output,uint32_t capacity){
 if(roots.empty()||roots.size()>1024||!capacity||
    output.count!=roots.size()-1||output.end()>capacity)return std::nullopt;
 std::vector<uint32_t> current(roots.begin(),roots.end()),unique=current,next;
 std::sort(unique.begin(),unique.end());
 if(std::adjacent_find(unique.begin(),unique.end())!=unique.end())return std::nullopt;
 for(auto root:roots)if(root>=capacity||(output.valid()&&root>=output.first&&root<output.end()))return std::nullopt;
 HybridAoGpuTopPlan p;
 p.links.reserve(output.count);next.reserve(roots.size());
 while(current.size()>1){
  const uint32_t first=uint32_t(p.links.size());
  next.clear();
  for(size_t i=0;i+1<current.size();i+=2){
   const uint32_t dst=output.first+uint32_t(p.links.size());
   p.links.push_back({dst,current[i],current[i+1],0});next.push_back(dst);
  }
  if(current.size()%2)next.push_back(current.back());
  p.levels.push_back({first,uint32_t(p.links.size())-first});
  current.swap(next);
 }
 p.root=current.front();
 return p;
}
inline constexpr uint32_t kHybridAoTopBatch=64;
struct alignas(16) HybridAoGpuTopParams {
 uint32_t counts[4]; // link count, node capacity, reserved
 HybridAoGpuTopLink links[kHybridAoTopBatch];
};
static_assert(sizeof(HybridAoGpuTopParams)==1040);
inline constexpr char hybridAoGpuTopBody[]=R"S(
 if(i>=counts.x)return;
 uvec4 link=links[i];
 if(link.x>=counts.y)return;
 Node n;n.lo=vec4(1.0);n.hi=vec4(-1.0);n.links=uvec4(0u);
 nodes[link.x]=n;
 if(link.y>=counts.y||link.z>=counts.y||link.y==link.z||
    link.x==link.y||link.x==link.z)return;
 Node a=nodes[link.y],b=nodes[link.z];
 for(uint k=0u;k<3u;++k){
  if(!(a.lo[k]<=a.hi[k]&&b.lo[k]<=b.hi[k]&&
    abs(a.lo[k])<=1000001.0&&abs(a.hi[k])<=1000001.0&&
    abs(b.lo[k])<=1000001.0&&abs(b.hi[k])<=1000001.0))return;
 }
 n.lo=min(a.lo,b.lo);n.hi=max(a.hi,b.hi);n.links=uvec4(0u,0u,link.y,link.z);
 nodes[link.x]=n;
)S";
inline std::string hybridAoGpuTopGlsl(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Node{vec4 lo,hi;uvec4 links;};
layout(std430,binding=0) buffer Nodes{Node nodes[];};
layout(std140,binding=8) uniform Params{uvec4 counts;uvec4 links[64];};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoGpuTopBody+"}";
}
inline std::string hybridAoGpuTopMsl(){
 // MSL uses p.links directly (constant address space).
 std::string body=hybridAoGpuTopBody;
 const auto at=body.find("links[i]");body.replace(at,8,"p.links[i]");
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Node{float4 lo,hi;uint4 links;};
struct Params{uint4 counts;uint4 links[64];};
kernel void cs_main(device Node* nodes [[buffer(0)]],constant Params& p [[buffer(8)]],
 uint i [[thread_position_in_grid]]){uint4 counts=p.counts;
)S"))+body+"}";
}
inline gfx::ComputeHandle createHybridAoGpuTop(gfx::Device& d){
 const auto g=hybridAoGpuTopGlsl(),m=hybridAoGpuTopMsl();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Hybrid AO regional TLAS";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,1u);
}
inline bool encodeHybridAoGpuTop(gfx::Device& d,gfx::ComputeHandle pipeline,
 HybridLightingBuffer nodes,uint32_t capacity,const HybridAoGpuTopPlan& plan){
 if(!pipeline.valid()||!nodes.handle.valid()||!capacity||plan.root>=capacity||
    uint64_t(capacity)*48>nodes.bytes)return false;
 gfx::BufferInfo info{};
 if(!d.bufferInfo(nodes.handle,info)||uint64_t(capacity)*48>info.logicalBytes)return false;
 // Every level depends only on BLAS roots or earlier levels. Batches inside
 // a level are independent. Separate ordered dispatches supply barriers.
 for(auto level:plan.levels){
  if(!level.count||uint64_t(level.first)+level.count>plan.links.size())return false;
  for(uint32_t offset=0;offset<level.count;offset+=kHybridAoTopBatch){
   HybridAoGpuTopParams u{};u.counts[0]=std::min(kHybridAoTopBatch,level.count-offset);u.counts[1]=capacity;
   std::copy_n(plan.links.begin()+level.first+offset,u.counts[0],u.links);
   if(!d.beginCompute(pipeline))return false;
   struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
   d.setComputeBuffer(0,nodes.handle);d.setComputeUniforms(&u,sizeof u);
   if(!d.dispatchChecked(u.counts[0]))return false;
  }
 }
 return true;
}
}
