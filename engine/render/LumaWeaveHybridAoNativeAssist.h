#pragma once
#include "LumaWeaveHybridAoNativeOpaqueValidation.h"
#include "LumaWeaveHybridAoNativeAssistAdaptive.h"
#include <array>
#include <memory>
#include <cstring>

namespace aiverse::render::hybrid {
// Hardware hits are distance hints only. Trace a shorter segment with the
// existing conservative opaque BVH algorithm, then accept only a proved
// nearest HIT strictly inside that prefix. No native miss is trusted.
// Otherwise run the original full traversal for this ray. The original
// rays, radius, evidence ABI and single HDR consumer remain unchanged.
struct HybridAoNativeAssistLayout {
 uint32_t rays{},prefixVisits{};
 uint64_t bytes{},work{};
 bool valid()const{return rays&&prefixVisits&&bytes&&work;}
};
inline HybridAoNativeAssistLayout hybridAoNativeAssistLayout(uint64_t rays,uint32_t maxVisits){
 if(!rays||rays>4000000||maxVisits<8||maxVisits>65536)return {};
 const uint32_t visits=std::min(32u,maxVisits/2);
 // Worst case, every ray runs hardware, prefix and full fallback. The
 // ordinary software request covers the latter; charge the rest here.
 uint64_t work=rays*(24ull*visits+4ull); // includes explicit decision write
 // Reduction overwrites the now-dead prefix buffers, no new GPU scratch.
 for(uint64_t n=rays;;){
  const uint64_t next=(n+127)/128;work+=n+next;
  if(next==1)break;
  n=next;
 }
 return {uint32_t(rays),visits,rays*96,work};
}
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativePrefixBody[] = "";
#else
inline constexpr char hybridAoNativePrefixBody[]=R"S(
 if(i>=counts.x)return;
 Ray r=rays[i],prefix;prefix.originMax=vec4(0.0);prefix.directionEpsilon=vec4(0.0);
 prefixRays[i]=prefix;
 Hit h=hits[i];float start=r.directionEpsilon.w,end=r.originMax.w;
 float t=h.distanceBary.x,u=h.distanceBary.y,v=h.distanceBary.z,w=1.0-u-v;
 float len=length(r.directionEpsilon.xyz);
 if(h.status.x!=1u||h.status.w!=0u||h.status.y==0u||h.status.y>counts.y||h.status.z>=counts.z||
    !(len>0.999&&len<1.001&&start>=0.0&&end>start&&end<=1e6&&
      t>start+settings.x&&t<end-settings.x&&u>settings.y&&v>settings.y&&w>settings.y&&
      u<=1.0&&v<=1.0&&w<=1.0))return;
 for(uint k=0u;k<3u;++k)if(!(abs(r.originMax[k])<=1e6))return;
 float slack=max(4.0*settings.x,0.0001*max(1.0,abs(t)));
 float cut=t+slack;
 // Do not pay for a prefix indistinguishable from the full segment.
 if(!(cut>t&&cut<end&&cut-start<0.9*(end-start)))return;
 prefix=r;prefix.originMax.w=cut;prefixRays[i]=prefix;
)S";
#endif
struct alignas(16) HybridAoNativePrefixParams {
 uint32_t counts[4]{}; // rays, instances, unique triangles, reserved
 float settings[4]{}; // distance error, barycentric guard, reserved
};
static_assert(sizeof(HybridAoNativePrefixParams)==32);
inline std::string hybridAoNativePrefixGLSL(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Ray{vec4 originMax,directionEpsilon;};
struct Hit{vec4 distanceBary;uvec4 status;};
layout(std430,binding=0) readonly buffer R{Ray rays[];};
layout(std430,binding=1) readonly buffer H{Hit hits[];};
layout(std430,binding=2) writeonly buffer P{Ray prefixRays[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoNativePrefixBody+"}";
#endif
}
inline std::string hybridAoNativePrefixMetal(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Ray{float4 originMax,directionEpsilon;};
struct Hit{float4 distanceBary;uint4 status;};
struct Params{uint4 counts;float4 settings;};
kernel void cs_main(const device Ray* rays [[buffer(0)]],const device Hit* hits [[buffer(1)]],
 device Ray* prefixRays [[buffer(2)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S")+hybridAoNativePrefixBody+"}";
#endif
}
inline gfx::ComputeHandle createHybridAoNativePrefix(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 if(!d.info().rayTracingHardware||!hybridAoComputeBackend(d,3))return {};
 auto g=hybridAoNativePrefixGLSL(),m=hybridAoNativePrefixMetal();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Native AO prefix rays";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,7u);
#endif
}
struct HybridAoNativeAssistCompleted {
 uint64_t sourceId{},revision{},view{},fence{};
 uint32_t rays{},invalid{},noPrefixFallback{},accepted{},prefixFallback{};
 bool valid{};
};
struct HybridAoNativeAssistReport {
 bool requested{},sceneReady{},encoded{},countsSubmitted{}; // submission, not measured speedup
 bool adaptive{},comparable{},selected{},warmGeometry{},attempted{};
 HybridAoNativeAssistTimingReport timing{};
 uint64_t sourceId{},revision{},view{},fence{};
 uint32_t rays{};
 HybridAoNativeAssistCompleted completed{};
};
// Exact histogram of the decision words from the actual fallback kernel.
// Distinct input/output buffers; first pass consumes uint decisions,
// later passes consume uint4 partial sums. Final 32 bytes include count
// and reserved zero words for validation after asynchronous readback.
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativeAssistReduceBody[] = "";
#else
inline constexpr char hybridAoNativeAssistReduceBody[]=R"S(
 if(i>=counts.y)return;
 uint first=i*128u,end=first+min(128u,counts.x-first);
 uvec4 sum=uvec4(0u);
 for(uint j=first;j<end;++j){
  if(counts.z==0u){
   uint v=inputWords[j];if(v<4u)sum[v]+=1u;
  }else{
   uint base=j*4u;
   sum+=uvec4(inputWords[base],inputWords[base+1u],inputWords[base+2u],inputWords[base+3u]);
  }
 }
 outputWords[i]=sum;
 if(counts.y==1u)outputWords[1]=uvec4(counts.w,0u,0u,0u);
)S";
#endif
inline gfx::ComputeHandle createHybridAoNativeAssistReduce(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 if(!hybridAoComputeBackend(d,2))return {};
 const auto g=std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer A{uint inputWords[];};
layout(std430,binding=1) writeonly buffer B{uvec4 outputWords[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoNativeAssistReduceBody+"}";
 const auto m=std::string(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec4 uint4
kernel void cs_main(const device uint* inputWords [[buffer(0)]],device uint4* outputWords [[buffer(1)]],
 constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S")+hybridAoNativeAssistReduceBody+"}";
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Native AO actual prefix decision counts";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,3u);
#endif
}
class HybridAoNativeAssistOwner {
 struct Mailbox {bool delivered{};std::vector<uint8_t> data;}; // RHI owner-thread callback
 struct Slot {
  HybridLightingBuffer hits{},prefixRays{},prefixEvidence{};
  uint64_t bytes{},fence{};
  uint32_t capacity{};
  bool ready{},retiring{};
  HybridAoNativeAssistCompleted ticket{};
  std::shared_ptr<Mailbox> mailbox;
 };
 std::array<Slot,3> slots_{};
 gfx::Device* dev_{};
 std::shared_ptr<gfx::GpuAllocationBudget> ledger_;
 gfx::ComputeHandle query_{},prefix_{},trace_{},fallback_{},reduce_{};
 HybridAoNativeAssistCompleted latest_{};
 bool busy_{},quarantined_{};
 bool healthy(uint64_t fence)const{return dev_&&dev_->gpuHealthy()&&dev_->gpuSubmissionFence()==fence;}
 void destroyHandles(Slot& s){
  for(auto b:{s.hits,s.prefixRays,s.prefixEvidence})if(b.handle.valid())dev_->destroyBuffer(b.handle);
  s.hits=s.prefixRays=s.prefixEvidence={};s.ready=false;s.mailbox.reset();s.ticket={};
 }
 void retire(Slot& s,uint64_t fence){destroyHandles(s);s.retiring=true;s.fence=fence;}
 void collectInternal(uint64_t completed){
  if(ledger_)ledger_->collect(completed);
  for(auto& s:slots_){
   if(s.retiring&&s.fence<=completed){if(s.bytes)ledger_->retire(size_t(s.bytes),0);s={};continue;}
   if(s.mailbox&&s.mailbox->delivered&&s.fence<=completed){
    auto c=s.ticket;uint32_t data[8]{};
    if(s.mailbox->data.size()==sizeof data){
     std::memcpy(data,s.mailbox->data.data(),sizeof data);
     if(uint64_t(data[0])+data[1]+data[2]+data[3]==c.rays&&data[4]==c.rays&&!data[5]&&!data[6]&&!data[7]){
      c.valid=true;c.invalid=data[0];c.noPrefixFallback=data[1];c.accepted=data[2];c.prefixFallback=data[3];
      if(c.fence>latest_.fence||(c.fence==latest_.fence&&c.view>=latest_.view))latest_=c;
     }
    }
    s.mailbox.reset();s.ticket={};
   }
  }
 }
 bool submitCounts(Slot& s,const HybridAoNativeOpaquePublication& native,uint32_t count,uint64_t fence){
  if(!reduce_.valid())reduce_=createHybridAoNativeAssistReduce(*dev_);
  if(!reduce_.valid()||!healthy(fence))return false;
  HybridLightingBuffer in=s.hits,out{};
  unsigned pass=0;
  for(uint32_t n=count;;){
   const uint32_t next=(n+127u)/128u;
   out=(pass&1u)?s.prefixEvidence:s.prefixRays;
   const uint64_t needed=next==1?32:uint64_t(next)*16;
   if(!hybridAoNativeCheckBuffer(*dev_,in,uint64_t(n)*(pass?16:4))||
      !hybridAoNativeCheckBuffer(*dev_,out,needed)||in.handle.id==out.handle.id||
      !dev_->beginCompute(reduce_))return false;
   bool encoded=false;
   {struct End{gfx::Device& d;~End(){d.endCompute();}} end{*dev_};
    dev_->setComputeBuffer(0,in.handle);dev_->setComputeBuffer(1,out.handle);
    const uint32_t u[]={n,next,pass?1u:0u,count};dev_->setComputeUniforms(u,sizeof u);
    encoded=dev_->dispatchChecked(next);}
   if(!encoded||!healthy(fence))return false;
   if(next==1)break;
   in=out;n=next;++pass;
  }
  auto box=std::make_shared<Mailbox>();std::weak_ptr<Mailbox> weak=box;
  if(!dev_->readBufferAsync(out.handle,32,[weak](std::vector<uint8_t> data){
   if(auto p=weak.lock()){p->data=std::move(data);p->delivered=true;}}))return false;
  s.ticket.sourceId=native.sourceId;s.ticket.revision=native.geometryRevision;
  s.ticket.view=native.sceneToken;s.ticket.fence=fence;s.ticket.rays=count;
  s.mailbox=std::move(box);
  return healthy(fence);
 }
 bool storage(HybridLightingBuffer& b,uint64_t size){
  if(!size||size>SIZE_MAX)return false;
  gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
  desc.size=size_t(size);desc.label="Native AO prefix scratch";
  b={dev_->createBuffer(desc),size};
  gfx::BufferInfo info{};
  return b.handle.valid()&&dev_->bufferInfo(b.handle,info)&&info.logicalBytes==size&&info.versions==1;
 }
 bool allocate(Slot& s,const HybridAoNativeAssistLayout& l,uint64_t fence){
  if(!ledger_->reserve(size_t(l.bytes)))return false;
  s.bytes=l.bytes;s.fence=fence;s.capacity=l.rays;
  s.ready=storage(s.hits,uint64_t(l.rays)*32)&&storage(s.prefixRays,uint64_t(l.rays)*32)&&
    storage(s.prefixEvidence,uint64_t(l.rays)*32);
  return s.ready;
 }
public:
 HybridAoNativeAssistOwner()=default;
 HybridAoNativeAssistOwner(const HybridAoNativeAssistOwner&)=delete;
 HybridAoNativeAssistOwner& operator=(const HybridAoNativeAssistOwner&)=delete;
 uint64_t bytes()const{uint64_t n=0;for(const auto& s:slots_)n+=s.bytes;return n;}
 void collect(uint64_t completed){
  if(dev_&&!quarantined_)collectInternal(std::min(completed,dev_->gpuCompletedFence()));
 }
 HybridAoNativeAssistCompleted latest(uint64_t source,uint64_t revision)const{
  return source&&revision&&latest_.sourceId==source&&latest_.revision==revision?latest_:HybridAoNativeAssistCompleted{};
 }
 // Writes only final AO evidence. Caller may overwrite the entire output
 // with the ordinary software path after a healthy refusal, BEFORE HDR.
 bool run(gfx::Device& d,const HybridAoNativeOpaquePublication& native,const HybridAoSoftwareScene& software,
          uint64_t token,HybridLightingBuffer rays,HybridLightingBuffer evidence,uint32_t count,
          float error,float tolerance,uint64_t memoryBudget,uint64_t workBudget,bool* countsSubmitted=nullptr){
  if(countsSubmitted)*countsSubmitted=false;
  const uint64_t fence=d.gpuSubmissionFence(),completed=d.gpuCompletedFence();
  const auto l=hybridAoNativeAssistLayout(count,software.maxVisits);
  if(busy_||quarantined_||(dev_&&dev_!=&d)||!l.valid()||l.bytes>memoryBudget||l.work>workBudget||
     memoryBudget>SIZE_MAX||!fence||fence<=completed||!d.gpuHealthy()||!d.info().rayTracingHardware||
     !native.matches(software.sourceId,token,fence)||native.geometryRevision!=software.sourceGeometryRevision||
     !software.matchesView(token,fence)||software.historySource!=5||software.cutout()||software.transmission()||
     !(error>=software.distanceError&&error<=1e6f&&tolerance>=0&&tolerance<=1e6f))return false;
  for(float x:software.origin)if(x!=0.f)return false;
  dev_=&d;if(!ledger_)ledger_=d.acquireGpuAllocationBudget();
  if(!ledger_)return false;
  collect(completed);
  Slot* chosen=nullptr;
  if(bytes()<=memoryBudget)for(auto& s:slots_)if(s.ready&&!s.retiring&&!s.mailbox&&s.fence<=completed&&s.capacity>=count){chosen=&s;break;}
  if(!chosen){
   for(auto& s:slots_)if(s.bytes&&!s.retiring&&!s.mailbox&&s.fence<=completed)retire(s,fence);
   if(bytes()>memoryBudget||l.bytes>memoryBudget-bytes())return false;
   for(auto& s:slots_)if(!s.bytes){chosen=&s;break;}
   if(!chosen)return false;
  }
  busy_=true;
  auto finish=[&](bool ok){busy_=false;if(!healthy(fence)){quarantined_=true;return false;}return ok;};
  try{
   if(!query_.valid())query_=createHybridAoNativeOpaqueQuery(d);
   if(!prefix_.valid())prefix_=createHybridAoNativePrefix(d);
   if(!trace_.valid())trace_=createHybridAoSoftwareTrace(d,true,false,false);
   if(!fallback_.valid())fallback_=createHybridAoSoftwareTrace(d,true,false,false,true);
   if(!query_.valid()||!prefix_.valid()||!trace_.valid()||!fallback_.valid())return finish(false);
   if(!chosen->ready&&!allocate(*chosen,l,fence))return finish(false);
   const HybridLightingBuffer all[]={rays,evidence,native.globalValidity,native.validity,
     software.triangles,software.nodes,software.instances,chosen->hits,chosen->prefixRays,chosen->prefixEvidence};
   const uint64_t rayBytes=uint64_t(count)*32;
   const uint64_t need[]={rayBytes,rayBytes,4,uint64_t(native.triangles)*4,
     uint64_t(software.triangleCount)*48,uint64_t(software.nodeCount)*48,uint64_t(software.instanceCount)*64,
     rayBytes,rayBytes,rayBytes};
   for(unsigned i=0;i<10;++i){
    if(!hybridAoNativeCheckBuffer(d,all[i],need[i]))return finish(false);
    for(unsigned j=0;j<i;++j)if(all[i].handle.id==all[j].handle.id)return finish(false);
   }
   chosen->fence=fence;
   if(!dispatchHybridAoNativeOpaqueQuery(d,query_,native,software.sourceId,token,rays,chosen->hits,count,count))
    return finish(false);
   if(!d.beginCompute(prefix_))return finish(false);
   bool encoded=false;
   {struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
    d.setComputeBuffer(0,rays.handle);d.setComputeBuffer(1,chosen->hits.handle);
    d.setComputeBuffer(2,chosen->prefixRays.handle);
    HybridAoNativePrefixParams u{{count,native.instances,native.triangles,0},{error,software.barycentricGuard,0,0}};
    d.setComputeUniforms(&u,sizeof u);encoded=d.dispatchChecked(count);}
   if(!encoded||!healthy(fence))return finish(false);
   // No hardware numeric result becomes evidence. Prefix is itself the
   // same conservative BVH traversal, with a small independent visit cap.
   auto limited=software;limited.maxVisits=l.prefixVisits;
   if(!dispatchHybridAoSoftwareTrace(d,trace_,limited,chosen->prefixRays,chosen->prefixEvidence,count,
       error,tolerance,uint64_t(count)*limited.visitWork()*limited.maxVisits)||!healthy(fence))return finish(false);
   // The hardware hit buffer is dead after prefix generation. Reuse its
   // first count uint words for explicit decisions in the fallback shader.
   if(!dispatchHybridAoSoftwareTrace(d,fallback_,software,rays,evidence,count,error,tolerance,
       uint64_t(count)*software.visitWork()*software.maxVisits,chosen->prefixRays,chosen->prefixEvidence,chosen->hits)||
      !healthy(fence))return finish(false);
   // Statistics are advisory. A healthy reduction/readback refusal must
   // not discard already valid evidence or cause a second trace.
   bool submitted=false;
   try{submitted=submitCounts(*chosen,native,count,fence);}catch(...){}
   if(countsSubmitted)*countsSubmitted=submitted;
   return finish(true);
  }catch(...){return finish(false);}
 }
 void trimCompleted(){
  if(!dev_||busy_||quarantined_||!dev_->gpuHealthy())return;
  const uint64_t completed=dev_->gpuCompletedFence(),fence=dev_->gpuSubmissionFence();
  collect(completed);if(!fence||fence<=completed)return;
  for(auto& s:slots_)if(s.bytes&&!s.retiring&&!s.mailbox&&s.fence<=completed)retire(s,fence);
 }
 bool canShutdown(uint64_t completed)const{
  if(busy_||quarantined_)return false;
  if(dev_)completed=std::min(completed,dev_->gpuCompletedFence());
  for(const auto& s:slots_)if(s.bytes&&s.fence>completed)return false;
  return true;
 }
 void shutdownAfterGpuIdle(){
  if(dev_){
   for(auto& s:slots_){destroyHandles(s);if(ledger_&&s.bytes)ledger_->retire(size_t(s.bytes),0);s={};}
   for(auto p:{query_,prefix_,trace_,fallback_,reduce_})if(p.valid())dev_->destroyCompute(p);
  }
  query_=prefix_=trace_=fallback_=reduce_={};dev_=nullptr;ledger_.reset();latest_={};busy_=quarantined_=false;
 }
};
}
