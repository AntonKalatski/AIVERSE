#pragma once
#include "LumaWeaveHybridAoNativeOpaqueValidation.h"
#include <array>
#include <memory>
#include <cstring>

namespace aiverse::render::hybrid {
// Diagnostic-only full-batch concordance. No second software traversal,
// no HDR writes and no CPU readback of geometry, rays or per-ray evidence.
struct HybridAoNativeDiagnosticLayout {
 uint32_t rays{},aWords{},bWords{}; // words here are uint4 records
 uint64_t bytes{},work{};
 bool valid()const{return rays&&bytes&&work;}
};
inline HybridAoNativeDiagnosticLayout hybridAoNativeDiagnosticLayout(uint64_t rays){
 if(!rays||rays>4000000)return {};
 HybridAoNativeDiagnosticLayout r{};r.rays=uint32_t(rays);
 r.bytes=rays*64+32; // hit + accepted evidence, final 2 uint4s
 r.work=rays*2; // query + concordance
 unsigned pass=0;
 for(uint32_t n=r.rays;;){
  const uint32_t next=(n+127u)/128u;
  r.work+=uint64_t(n)+next;
  if(next==1)break;
  if((pass++&1u)==0)r.aWords=std::max(r.aWords,next);
  else r.bWords=std::max(r.bWords,next);
  n=next;
 }
 r.bytes+=16ull*(uint64_t(r.aWords)+r.bWords);
 return r;
}
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativeDiagnosticReduceBody[] = "";
#else
inline constexpr char hybridAoNativeDiagnosticReduceBody[]=R"S(
 if(i>=counts.y)return;
 uint first=i*128u,end=first+min(128u,counts.x-first);
 uvec4 sum=uvec4(0u);
 for(uint j=first;j<end;++j){
  if(counts.z==0u){
   uint base=j*8u+4u;
   uint known=inputWords[base],hit=inputWords[base+1u],distance=inputWords[base+2u],conflict=inputWords[base+3u];
   if(conflict!=0u)sum.z+=1u;
   else if(known==1u&&hit==1u&&distance==1u)sum.x+=1u;
   else if(known==1u&&hit==0u&&distance==0u)sum.y+=1u;
   else sum.w+=1u;
  }else{
   uint base=j*4u;
   sum+=uvec4(inputWords[base],inputWords[base+1u],inputWords[base+2u],inputWords[base+3u]);
  }
 }
 outputWords[i]=sum;
 if(counts.y==1u)outputWords[1]=uvec4(globalValidity[0],counts.w,0u,0u);
)S";
#endif
inline std::string hybridAoNativeDiagnosticReduceGLSL(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer A{uint inputWords[];};
layout(std430,binding=1) writeonly buffer B{uvec4 outputWords[];};
layout(std430,binding=2) readonly buffer C{uint globalValidity[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoNativeDiagnosticReduceBody+"}";
#endif
}
inline std::string hybridAoNativeDiagnosticReduceMetal(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec4 uint4
kernel void cs_main(const device uint* inputWords [[buffer(0)]],device uint4* outputWords [[buffer(1)]],
 const device uint* globalValidity [[buffer(2)]],constant uint4& counts [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
)S")+hybridAoNativeDiagnosticReduceBody+"}";
#endif
}
inline gfx::ComputeHandle createHybridAoNativeDiagnosticReduce(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 if(!hybridAoComputeBackend(d,3))return {};
 auto g=hybridAoNativeDiagnosticReduceGLSL(),m=hybridAoNativeDiagnosticReduceMetal();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Native AO diagnostic counts";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;
 return createHybridAoPortableCompute(d,desc,7u);
#endif
}
struct HybridAoNativeDiagnosticCompleted {
 uint64_t sourceId{},view{},fence{},revision{};
 uint32_t agreedHits{},agreedMisses{},conflicts{},unknown{},rays{};
 bool valid{},geometryValid{};
};
struct HybridAoNativeDiagnosticReport {
 uint64_t sourceId{},submittedView{},submittedFence{};
 uint32_t submittedRays{};
 bool requested{},sceneReady{},submitted{};
 HybridAoNativeDiagnosticCompleted completed{};
};
class HybridAoNativeDiagnosticOwner {
 struct Mailbox {bool delivered{};std::vector<uint8_t> data;}; // RHI callback on owner thread
 struct Slot {
  HybridLightingBuffer hits{},accepted{},a{},b{},final{};
  uint64_t bytes{},fence{};
  uint32_t capacity{};
  bool ready{},retiring{};
  HybridAoNativeDiagnosticCompleted ticket{};
  std::shared_ptr<Mailbox> mailbox;
 };
 std::array<Slot,3> slots_{};
 gfx::Device* dev_{};
 std::shared_ptr<gfx::GpuAllocationBudget> ledger_;
 gfx::ComputeHandle query_{},compare_{},reduce_{};
 HybridAoNativeDiagnosticCompleted latest_{};
 bool busy_{},quarantined_{};
 bool healthy(uint64_t fence)const{return dev_&&dev_->gpuHealthy()&&dev_->gpuSubmissionFence()==fence;}
 void destroyHandles(Slot& s){
  for(auto b:{s.hits,s.accepted,s.a,s.b,s.final})if(b.handle.valid())dev_->destroyBuffer(b.handle);
  s.hits=s.accepted=s.a=s.b=s.final={};s.ready=false;s.mailbox.reset();s.ticket={};
 }
 void retire(Slot& s,uint64_t fence){destroyHandles(s);s.retiring=true;s.fence=fence;}
 bool storage(HybridLightingBuffer& b,uint64_t size){
  if(!size||size>SIZE_MAX)return false;
  gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
  desc.size=size_t(size);desc.label="Native AO diagnostic scratch";
  b={dev_->createBuffer(desc),size};
  gfx::BufferInfo info{};
  return b.handle.valid()&&dev_->bufferInfo(b.handle,info)&&info.logicalBytes==size&&info.versions==1;
 }
 bool allocate(Slot& s,const HybridAoNativeDiagnosticLayout& layout,uint64_t fence){
  if(!ledger_->reserve(size_t(layout.bytes)))return false;
  s.bytes=layout.bytes;s.fence=fence;s.capacity=layout.rays;
  s.ready=storage(s.hits,uint64_t(layout.rays)*32)&&storage(s.accepted,uint64_t(layout.rays)*32)&&
    (!layout.aWords||storage(s.a,uint64_t(layout.aWords)*16))&&
    (!layout.bWords||storage(s.b,uint64_t(layout.bWords)*16))&&storage(s.final,32);
  return s.ready;
 }
 bool reduce(Slot& s,HybridLightingBuffer global,uint32_t count,uint64_t fence){
  HybridLightingBuffer input=s.accepted;
  unsigned pass=0;
  for(uint32_t n=count;;){
   const uint32_t next=(n+127u)/128u;
   auto output=next==1?s.final:((pass&1u)?s.b:s.a);
   if(!hybridAoNativeCheckBuffer(*dev_,input,uint64_t(n)*(pass?16:32))||
      !hybridAoNativeCheckBuffer(*dev_,output,next==1?32:uint64_t(next)*16)||
      input.handle.id==output.handle.id||global.handle.id==input.handle.id||global.handle.id==output.handle.id||
      !dev_->beginCompute(reduce_))return false;
   bool encoded=false;
   {struct End{gfx::Device& d;~End(){d.endCompute();}} end{*dev_};
    dev_->setComputeBuffer(0,input.handle);dev_->setComputeBuffer(1,output.handle);dev_->setComputeBuffer(2,global.handle);
    const uint32_t u[]={n,next,pass?1u:0u,count};dev_->setComputeUniforms(u,sizeof u);
    encoded=dev_->dispatchChecked(next);}
   if(!encoded||!healthy(fence))return false;
   if(next==1)return true;
   input=output;n=next;++pass;
  }
 }
public:
 HybridAoNativeDiagnosticOwner()=default;
 HybridAoNativeDiagnosticOwner(const HybridAoNativeDiagnosticOwner&)=delete;
 HybridAoNativeDiagnosticOwner& operator=(const HybridAoNativeDiagnosticOwner&)=delete;
 uint64_t bytes()const{uint64_t n=0;for(const auto& s:slots_)n+=s.bytes;return n;}
 HybridAoNativeDiagnosticCompleted latest(uint64_t world)const{return world&&latest_.sourceId==world?latest_:HybridAoNativeDiagnosticCompleted{};}
 void collect(uint64_t completed){
  if(!dev_||quarantined_)return;
  completed=std::min(completed,dev_->gpuCompletedFence());
  if(ledger_)ledger_->collect(completed);
  for(auto& s:slots_){
   if(s.retiring&&s.fence<=completed){if(s.bytes)ledger_->retire(size_t(s.bytes),0);s={};continue;}
   if(s.mailbox&&s.mailbox->delivered&&s.fence<=completed){
    uint32_t data[8]{};
    auto c=s.ticket;
    if(s.mailbox->data.size()==sizeof data){
     std::memcpy(data,s.mailbox->data.data(),sizeof data);
     const uint64_t total=uint64_t(data[0])+data[1]+data[2]+data[3];
     if(total==c.rays&&data[4]<=1&&data[5]==c.rays&&!data[6]&&!data[7]&&
        (data[4]==1||(data[0]==0&&data[1]==0&&data[2]==0))){
      c.valid=true;c.geometryValid=data[4]==1;
      c.agreedHits=data[0];c.agreedMisses=data[1];c.conflicts=data[2];c.unknown=data[3];
      if(c.fence>latest_.fence||(c.fence==latest_.fence&&c.view>=latest_.view))latest_=c;
     }
    }
    s.mailbox.reset();s.ticket={};
   }
  }
 }
 bool submit(gfx::Device& d,const HybridAoNativeOpaquePublication& native,const HybridAoSoftwareScene& software,
  uint64_t token,HybridLightingBuffer rays,HybridLightingBuffer reference,uint32_t count,float error,float tolerance,
  uint64_t memoryBudget,uint64_t workBudget){
  const uint64_t fence=d.gpuSubmissionFence(),completed=d.gpuCompletedFence();
  const auto layout=hybridAoNativeDiagnosticLayout(count);
  if(busy_||quarantined_||(dev_&&dev_!=&d)||!layout.valid()||layout.bytes>memoryBudget||
    layout.work>workBudget||memoryBudget>SIZE_MAX||!fence||fence<=completed||!d.gpuHealthy()||
    !d.info().rayTracingHardware||!native.matches(software.sourceId,token,fence)||
    native.geometryRevision!=software.sourceGeometryRevision||!software.matchesView(token,fence)||
    software.historySource!=5||software.cutout()||software.transmission()||
    !(error>=software.distanceError&&error<=1e6f&&tolerance>=0&&tolerance<=1e6f))return false;
  for(float x:software.origin)if(x!=0.f)return false;
  dev_=&d;if(!ledger_)ledger_=d.acquireGpuAllocationBudget();
  if(!ledger_)return false;
  collect(completed);
  Slot* chosen=nullptr;
  if(bytes()<=memoryBudget)for(auto& s:slots_)if(s.ready&&!s.retiring&&!s.mailbox&&s.fence<=completed&&s.capacity>=count){chosen=&s;break;}
  if(!chosen){
   // Never reclaim bytes from a backend-deferred destroy in the same frame.
   for(auto& s:slots_)if(s.bytes&&!s.retiring&&!s.mailbox&&s.fence<=completed)retire(s,fence);
   if(bytes()>memoryBudget||layout.bytes>memoryBudget-bytes())return false;
   for(auto& s:slots_)if(!s.bytes){chosen=&s;break;}
   if(!chosen)return false;
  }
  busy_=true;
  auto finish=[&](bool ok){busy_=false;if(!healthy(fence)){quarantined_=true;return false;}return ok;};
  try{
   if(!query_.valid())query_=createHybridAoNativeOpaqueQuery(d);
   if(!compare_.valid())compare_=createHybridAoNativeOpaqueCompare(d);
   if(!reduce_.valid())reduce_=createHybridAoNativeDiagnosticReduce(d);
   if(!query_.valid()||!compare_.valid()||!reduce_.valid())return finish(false);
   if(!chosen->ready&&!allocate(*chosen,layout,fence))return finish(false);
   HybridAoNativeOpaqueValidationBuffers b{rays,chosen->hits,reference,chosen->accepted};
   if(!validateHybridAoNativeOpaqueBuffers(d,native,software,b,count))return finish(false);
   // All diagnostic buffers must be distinct from all borrowed resources,
   // including the otherwise unused reduction scratch.
   const HybridLightingBuffer all[]={rays,reference,native.globalValidity,native.validity,
     software.triangles,software.nodes,software.instances,chosen->hits,chosen->accepted,chosen->a,chosen->b,chosen->final};
   for(unsigned i=0;i<12;++i)if(all[i].handle.valid())for(unsigned j=0;j<i;++j)
    if(all[j].handle.valid()&&all[i].handle.id==all[j].handle.id)return finish(false);
   chosen->fence=fence;
   if(!dispatchHybridAoNativeOpaqueQuery(d,query_,native,software.sourceId,token,rays,chosen->hits,count,count))return finish(false);
   HybridAoNativeOpaqueCompareParams u{{count,native.instances,native.triangles,0},{error,tolerance,software.barycentricGuard,0}};
   if(!d.beginCompute(compare_))return finish(false);
   bool encoded=false;
   {struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
    d.setComputeBuffer(0,rays.handle);d.setComputeBuffer(1,chosen->hits.handle);
    d.setComputeBuffer(2,reference.handle);d.setComputeBuffer(3,native.globalValidity.handle);
    d.setComputeBuffer(4,chosen->accepted.handle);d.setComputeUniforms(&u,sizeof u);encoded=d.dispatchChecked(count);}
   if(!encoded||!healthy(fence)||!reduce(*chosen,native.globalValidity,count,fence))return finish(false);
   auto box=std::make_shared<Mailbox>();std::weak_ptr<Mailbox> weak=box;
   if(!d.readBufferAsync(chosen->final.handle,32,[weak](std::vector<uint8_t> data){
       if(auto p=weak.lock()){p->data=std::move(data);p->delivered=true;}}))return finish(false);
   chosen->mailbox=std::move(box);
   chosen->ticket.sourceId=native.sourceId;chosen->ticket.view=token;chosen->ticket.fence=fence;
   chosen->ticket.revision=native.geometryRevision;chosen->ticket.rays=count;
   return finish(true);
  }catch(...){return finish(false);}
 }
 void trimCompleted(){
  if(!dev_||busy_||quarantined_||!dev_->gpuHealthy())return;
  const uint64_t completed=dev_->gpuCompletedFence(),fence=dev_->gpuSubmissionFence();
  collect(completed);
  if(fence<=completed)return;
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
   for(auto p:{query_,compare_,reduce_})if(p.valid())dev_->destroyCompute(p);
  }
  query_=compare_=reduce_={};dev_=nullptr;ledger_.reset();latest_={};busy_=quarantined_=false;
 }
};
}
