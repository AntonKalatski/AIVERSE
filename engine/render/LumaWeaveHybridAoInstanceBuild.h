#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoInstanceAbi.h"
#include "LumaWeaveHybridAoRegionalArena.h"

namespace aiverse::render::hybrid {
inline constexpr uint32_t kHybridAoInstanceBatch=16;
struct alignas(16) HybridAoGpuInstanceParams {
 uint32_t counts[4]{}; // row count, node capacity, instance capacity, reserved
 HybridAoGpuInstanceBuildRow rows[kHybridAoInstanceBatch]{};
};
static_assert(sizeof(HybridAoGpuInstanceParams)==2064);

inline constexpr char hybridAoGpuInstanceBody[]=R"S(
 if(i>=counts.x)return;
 BuildRow row=ROWS(i);uvec4 addr=row.addresses;
 if(addr.x>=counts.y||addr.z>=counts.z)return;
 Node n;n.lo=vec4(1.0);n.hi=vec4(-1.0);n.links=uvec4(0u);
 nodes[addr.x]=n;
 Instance rec=row.record;rec.metrics.y=0.0;instances[addr.z]=rec;
 if(addr.y>=counts.y||addr.x==addr.y)return;
 Node root=nodes[addr.y];
 for(uint k=0u;k<3u;++k)
  if(!(root.lo[k]<=root.hi[k]&&abs(root.lo[k])<=1000001.0&&abs(root.hi[k])<=1000001.0))return;
 if(root.links.y==0xffffffffu||row.record.metrics.y!=1.0)return;
 // Transform all eight corners. Host padding covers float arithmetic and
 // coordinate-frame conversion error, as in the underlying BLAS contract.
 vec3 lo=vec3(1e6),hi=vec3(-1e6);
 for(uint k=0u;k<8u;++k){
  vec4 p=vec4((k&1u)!=0u?root.hi.x:root.lo.x,
              (k&2u)!=0u?root.hi.y:root.lo.y,
              (k&4u)!=0u?root.hi.z:root.lo.z,1.0);
  vec3 q=vec3(dot(row.f0,p),dot(row.f1,p),dot(row.f2,p));
  if(!(abs(q.x)<=1e6&&abs(q.y)<=1e6&&abs(q.z)<=1e6))return;
  lo=min(lo,q);hi=max(hi,q);
 }
 n.lo=vec4(lo,0.0);n.hi=vec4(hi,0.0);
 n.links=uvec4(addr.z,0xffffffffu,addr.y,0u);
 instances[addr.z]=row.record;nodes[addr.x]=n;
)S";
inline constexpr char hybridAoGpuInstanceTypes[]=R"S(
struct Node{vec4 lo,hi;uvec4 links;};
struct Instance{vec4 i0,i1,i2,metrics;};
struct BuildRow{uvec4 addresses;vec4 f0,f1,f2;Instance record;};
)S";
inline std::string hybridAoGpuInstanceGlsl(){
 return std::string(R"S(#version 450
#define ROWS(i) rows[i]
layout(local_size_x=64) in;
)S")+hybridAoGpuInstanceTypes+R"S(
layout(std430,binding=0) buffer Nodes{Node nodes[];};
layout(std430,binding=1) writeonly buffer Instances{Instance instances[];};
layout(std140,binding=8) uniform Params{uvec4 counts;BuildRow rows[16];};
void main(){uint i=gl_GlobalInvocationID.x;
)S"+hybridAoGpuInstanceBody+"}";
}
inline std::string hybridAoGpuInstanceMsl(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
#define ROWS(i) p.rows[i]
)S"))+hybridAoGpuInstanceTypes+AIVERSE_MSL_SOURCE(R"S(
struct Params{uint4 counts;BuildRow rows[16];};
kernel void cs_main(device Node* nodes [[buffer(0)]],device Instance* instances [[buffer(1)]],
 constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){uint4 counts=p.counts;
)S")+hybridAoGpuInstanceBody+"}";
}
inline gfx::ComputeHandle createHybridAoGpuInstanceLeaves(gfx::Device& d){
 const auto g=hybridAoGpuInstanceGlsl(),m=hybridAoGpuInstanceMsl();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Hybrid AO instance leaves";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,3u);
}
inline bool encodeHybridAoGpuInstanceLeaves(gfx::Device& d,gfx::ComputeHandle pipeline,
 HybridLightingBuffer nodes,uint32_t nc,HybridLightingBuffer instances,uint32_t ic,
 std::span<const HybridAoGpuInstanceBuildRow> rows){
 if(!pipeline.valid()||!nodes.handle.valid()||!instances.handle.valid()||
    nodes.handle.id==instances.handle.id||rows.empty()||rows.size()>1024||
    uint64_t(nc)*48>nodes.bytes||uint64_t(ic)*64>instances.bytes)return false;
 gfx::BufferInfo nb{},ib{};
 if(!d.bufferInfo(nodes.handle,nb)||!d.bufferInfo(instances.handle,ib)||
    uint64_t(nc)*48>nb.logicalBytes||uint64_t(ic)*64>ib.logicalBytes)return false;
 // The owner supplies disjoint leaf/record destinations and pinned BLAS roots.
 // Validate all row addresses before encoding any batch.
 std::vector<uint32_t> leaves,records;
 leaves.reserve(rows.size());records.reserve(rows.size());
 for(const auto& r:rows){
  if(r.addresses[0]>=nc||r.addresses[1]>=nc||r.addresses[2]>=ic||
     r.addresses[0]==r.addresses[1]||r.record.metrics[1]!=1)return false;
  leaves.push_back(r.addresses[0]);records.push_back(r.addresses[2]);
 }
 std::sort(leaves.begin(),leaves.end());std::sort(records.begin(),records.end());
 if(std::adjacent_find(leaves.begin(),leaves.end())!=leaves.end()||
    std::adjacent_find(records.begin(),records.end())!=records.end())return false;
 for(const auto& r:rows)if(std::binary_search(leaves.begin(),leaves.end(),r.addresses[1]))return false;
 for(size_t offset=0;offset<rows.size();offset+=kHybridAoInstanceBatch){
  HybridAoGpuInstanceParams u{};u.counts[0]=uint32_t(std::min<size_t>(kHybridAoInstanceBatch,rows.size()-offset));
  u.counts[1]=nc;u.counts[2]=ic;
  std::copy_n(rows.begin()+offset,u.counts[0],u.rows);
  if(!d.beginCompute(pipeline))return false;
  struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
  d.setComputeBuffer(0,nodes.handle);d.setComputeBuffer(1,instances.handle);
  d.setComputeUniforms(&u,sizeof u);
  if(!d.dispatchChecked(u.counts[0]))return false;
 }
 return true;
}
}
