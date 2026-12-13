#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoGpuBuild.h"
#include <memory>
#include <array>
#include <cstring>

namespace aiverse::render::hybrid {
// Each probe samples at most 64 internal heap nodes. This is a relative
// spatial-quality heuristic, not a measured traversal time or exact SAH.
inline constexpr uint32_t kHybridAoQualitySamples=64,kHybridAoQualityProbes=32;
inline uint64_t hybridAoQualityWork(uint32_t internal){
 return internal?1ull+16ull*std::min(internal,kHybridAoQualitySamples):0;
}
struct alignas(16) HybridAoGpuQualitySample {
 float cost{},overlap{},samples{},valid{};
 bool usable()const{
  return valid==1&&std::isfinite(cost)&&cost>=0&&cost<=2.001f&&
   std::isfinite(overlap)&&overlap>=0&&overlap<=1.001f&&
   samples>=1&&samples<=kHybridAoQualitySamples&&std::floor(samples)==samples;
 }
};
static_assert(sizeof(HybridAoGpuQualitySample)==16);
struct HybridAoGpuQualityState {
 HybridAoGpuQualitySample baseline{},latest{};
 bool wantsRebuild(const HybridAoGpuQualityPolicy& p,uint32_t refits)const{
  if(!p.enabled||!p.valid()||refits<p.minRefits||!baseline.usable()||!latest.usable()||
     baseline.samples!=latest.samples)return false;
  return (latest.cost>=baseline.cost*p.costGrowth&&latest.cost-baseline.cost>=0.05f)||
         latest.overlap-baseline.overlap>=p.overlapGrowth;
 }
};
struct alignas(16) HybridAoGpuQualityRange {uint32_t root{},internal{},nodes{},reserved{};};
struct alignas(16) HybridAoGpuQualityParams {
 uint32_t counts[4]{}; // probes, node capacity, reserved
 HybridAoGpuQualityRange ranges[kHybridAoQualityProbes]{};
};
static_assert(sizeof(HybridAoGpuQualityParams)==528);
inline constexpr char hybridAoGpuQualityMath[]=R"S(
bool goodBox(Node b){
 for(uint k=0u;k<3u;++k)
  if(!(b.lo[k]<=b.hi[k]&&abs(b.lo[k])<=1000001.0&&abs(b.hi[k])<=1000001.0))return false;
 return true;
}
float boxArea(vec3 e){return e.x*e.y+e.x*e.z+e.y*e.z;}
)S";
inline constexpr char hybridAoGpuQualityBody[]=R"S(
 if(i>=counts.x)return;
 results[i]=vec4(0.0);
 uvec4 r=RANGE(i);
 if(r.y==0u||r.z==0u||r.x>=counts.y||r.z>counts.y-r.x||r.y>(r.z-1u)/2u)return;
 if(!goodBox(nodes[r.x]))return;
 uint samples=min(r.y,64u);
 float cost=0.0,overlap=0.0;
 for(uint j=0u;j<samples;++j){
  uint local=(j*r.y)/samples,at=r.x+local;
  uint left=r.x+2u*local+1u,right=left+1u;
  if(right>=r.x+r.z)return;
  Node p=nodes[at],a=nodes[left],b=nodes[right];
  if(!goodBox(p)||!goodBox(a)||!goodBox(b)||
     p.links.y!=0u||p.links.z!=left||p.links.w!=right)return;
  vec3 e=p.hi.xyz-p.lo.xyz;
  float scale=max(e.x,max(e.y,e.z));
  if(!(scale>0.0))return;
  float area=boxArea(e/scale);
  if(!(area>1e-20))return; // degenerate sampled parent: advisory data unavailable
  float child=(boxArea((a.hi.xyz-a.lo.xyz)/scale)+boxArea((b.hi.xyz-b.lo.xyz)/scale))/area;
  vec3 overlapExtent=min(a.hi.xyz,b.hi.xyz)-max(a.lo.xyz,b.lo.xyz);
  bool intersects=true;
  // Planar nodes may overlap in their nonzero axes; mere boundary contact
  // on an active parent axis is not counted as spatial overlap.
  for(uint k=0u;k<3u;++k)if((e[k]>0.0&&overlapExtent[k]<=0.0)||overlapExtent[k]<0.0)intersects=false;
  float overlapArea=intersects?boxArea(max(overlapExtent,vec3(0.0))/scale)/area:0.0;
  if(!(child>=0.0&&child<=2.001&&overlapArea>=0.0&&overlapArea<=1.001))return;
  cost+=child;overlap+=overlapArea;
 }
 results[i]=vec4(cost/float(samples),overlap/float(samples),float(samples),1.0);
)S";
inline std::string hybridAoGpuQualityGlsl(){
 return std::string(R"S(#version 450
#define RANGE(i) ranges[i]
layout(local_size_x=32) in;
struct Node{vec4 lo,hi;uvec4 links;};
layout(std430,binding=0) readonly buffer Nodes{Node nodes[];};
layout(std430,binding=1) writeonly buffer Results{vec4 results[];};
layout(std140,binding=8) uniform Params{uvec4 counts;uvec4 ranges[32];};
)S")+hybridAoGpuQualityMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridAoGpuQualityBody+"}";
}
inline std::string hybridAoGpuQualityMsl(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
#define RANGE(i) p.ranges[i]
struct Node{float4 lo,hi;uint4 links;};
struct Params{uint4 counts;uint4 ranges[32];};
)S"))+hybridAoGpuQualityMath+AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device Node* nodes [[buffer(0)]],device float4* results [[buffer(1)]],
 constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;
)S")+hybridAoGpuQualityBody+"}";
}
inline gfx::ComputeHandle createHybridAoGpuQuality(gfx::Device& d){
 const auto g=hybridAoGpuQualityGlsl(),m=hybridAoGpuQualityMsl();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Hybrid AO BVH quality";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=32;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,3u);
}
struct HybridAoQualityTicket {
 HybridAoGpuQualityRange range{};
 uint64_t sortEpoch{},revision{};
 uint32_t slot{};
 bool baseline{};
};
struct HybridAoQualityFeedback {
 HybridAoQualityTicket ticket{};
 HybridAoGpuQualitySample sample{};
};
// One small result buffer per pending batch. RHI owns its own asynchronous
// transfer staging (charged to the device transfer budget). No wait/readBuffer.
// Callback only captures a weak mailbox; no dangling owner or slot pointer.
class HybridAoQualityProbe {
 struct Mailbox {bool delivered{};std::vector<uint8_t> bytes;};
 struct Batch {
  HybridLightingBuffer output{};
  uint64_t fence{};
  std::shared_ptr<Mailbox> mailbox;
  std::array<HybridAoQualityTicket,kHybridAoQualityProbes> tickets{};
  uint32_t count{};
 };
 std::array<Batch,3> batches_{};
 gfx::Device* device_{};
 gfx::ComputeHandle pipeline_{};
 bool quarantined_{};
 static constexpr uint64_t kBytes=sizeof(HybridAoGpuQualitySample)*kHybridAoQualityProbes;
 void release(Batch& b){
  if(device_&&b.output.handle.valid())device_->destroyBuffer(b.output.handle);
  b={};
 }
public:
 HybridAoQualityProbe()=default;
 HybridAoQualityProbe(const HybridAoQualityProbe&)=delete;
 HybridAoQualityProbe& operator=(const HybridAoQualityProbe&)=delete;
 uint64_t bytes()const{
  uint64_t n=0;for(auto& b:batches_)n+=b.output.bytes;return n;
 }
 uint64_t pinnedBytes(uint64_t completed)const{
  if(device_)completed=std::min(completed,device_->gpuCompletedFence());
  uint64_t n=0;for(auto& b:batches_)if(b.fence>completed)n+=b.output.bytes;return n;
 }
 bool aliases(gfx::BufferHandle h)const{
  for(auto& b:batches_)if(h.valid()&&h.id==b.output.handle.id)return true;return false;
 }
 bool quarantined()const{return quarantined_;}
 void quarantine(){quarantined_=true;}
 template<class Consume>void collect(uint64_t completed,Consume&& consume){
  if(quarantined_||!device_)return;
  completed=std::min(completed,device_->gpuCompletedFence());
  for(auto& b:batches_)if(b.count&&b.fence<=completed&&b.mailbox&&b.mailbox->delivered){
   const auto& data=b.mailbox->bytes;
   for(uint32_t i=0;i<b.count;++i){
    HybridAoGpuQualitySample s{};
    if(data.size()==size_t(b.count)*sizeof s)std::memcpy(&s,data.data()+size_t(i)*sizeof s,sizeof s);
    consume(HybridAoQualityFeedback{b.tickets[i],s});
   }
   b.mailbox.reset();b.count=0;
  }
 }
 bool canShutdown(uint64_t completed)const{
  if(quarantined_)return false;
  if(device_)completed=std::min(completed,device_->gpuCompletedFence());
  for(auto& b:batches_)if(b.fence>completed)return false;
  return true;
 }
 void trimCompleted(uint64_t target,uint64_t completed){
  if(quarantined_)return;
  if(device_)completed=std::min(completed,device_->gpuCompletedFence());
  for(auto& b:batches_)if(bytes()>target&&b.output.bytes&&b.fence<=completed)release(b);
 }
 bool submit(gfx::Device& d,HybridLightingBuffer nodes,uint32_t capacity,
             std::span<const HybridAoQualityTicket> tickets,uint64_t budget){
  const uint64_t fence=d.gpuSubmissionFence(),completed=d.gpuCompletedFence();
  if(quarantined_||(device_&&device_!=&d)||!fence||fence<=completed||!d.gpuHealthy()||
     !nodes.handle.valid()||nodes.bytes<uint64_t(capacity)*48||!capacity||capacity>4000000||
     tickets.empty()||tickets.size()>kHybridAoQualityProbes)return false;
  HybridAoGpuQualityParams u{};u.counts[0]=uint32_t(tickets.size());u.counts[1]=capacity;
  for(size_t i=0;i<tickets.size();++i){
   const auto& t=tickets[i];const auto& r=t.range;
   if(!t.sortEpoch||!t.revision||!r.internal||uint64_t(r.nodes)!=2ull*r.internal+1||
      uint64_t(r.root)+r.nodes>capacity)return false;
   u.ranges[i]=r;
  }
  gfx::BufferInfo info{};
  if(!d.bufferInfo(nodes.handle,info)||info.logicalBytes<uint64_t(capacity)*48)return false;
  device_=&d;
  Batch* chosen=nullptr;
  for(auto& b:batches_)if(!b.count&&b.fence<=completed&&b.output.handle.valid()){chosen=&b;break;}
  if(!chosen){
   for(auto& b:batches_)if(!b.output.bytes){chosen=&b;break;}
   if(!chosen)return false;
   if(bytes()>budget||kBytes>budget-bytes())return false;
  }else if(bytes()>budget)return false;
  try{
   if(!pipeline_.valid())pipeline_=createHybridAoGpuQuality(d);
   if(!pipeline_.valid())return false;
   chosen->fence=fence;
   if(!chosen->output.handle.valid()){
    gfx::BufferDesc b{};b.type=gfx::BufferType::Storage;b.usage=gfx::Usage::Immutable;
    b.size=size_t(kBytes);b.label="Hybrid AO quality results";
    chosen->output={d.createBuffer(b),kBytes};
    if(!chosen->output.handle.valid())return false;
   }
   if(chosen->output.handle.id==nodes.handle.id||!d.beginCompute(pipeline_))return false;
   bool ok=false;
   {struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
    d.setComputeBuffer(0,nodes.handle);d.setComputeBuffer(1,chosen->output.handle);
    d.setComputeUniforms(&u,sizeof u);ok=d.dispatchChecked(u.counts[0]);}
   if(!d.gpuHealthy()||d.gpuSubmissionFence()!=fence){quarantine();return false;}
   if(!ok)return false;
   auto box=std::make_shared<Mailbox>();
   std::weak_ptr<Mailbox> weak=box;
   if(!d.readBufferAsync(chosen->output.handle,size_t(tickets.size())*sizeof(HybridAoGpuQualitySample),
     [weak](std::vector<uint8_t> data){if(auto p=weak.lock()){p->bytes=std::move(data);p->delivered=true;}})){
    if(!d.gpuHealthy()||d.gpuSubmissionFence()!=fence)quarantine();
    return false;
   }
   chosen->mailbox=std::move(box);chosen->count=uint32_t(tickets.size());
   std::copy(tickets.begin(),tickets.end(),chosen->tickets.begin());
   if(!d.gpuHealthy()||d.gpuSubmissionFence()!=fence){quarantine();return false;}
   return true;
  }catch(...){quarantine();return false;}
 }
 void shutdownAfterGpuIdle(){
  for(auto& b:batches_)release(b);
  if(device_&&pipeline_.valid())device_->destroyCompute(pipeline_);
  pipeline_={};device_=nullptr;quarantined_=false;
 }
};
}
