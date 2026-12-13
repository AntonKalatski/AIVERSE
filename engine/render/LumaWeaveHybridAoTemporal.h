#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoOwner.h"
#include "LumaWeaveHybridAoComputeBackend.h"
#include "HybridAoReactiveHistory.h"
#include "LumaWeaveHybridAoPoseHistoryBounds.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
namespace aiverse::render::hybrid {
// Stable view identity + explicit host revision of ALL relevant occluders,
// receiver transforms/materials, streaming and world origin. Camera cuts
// increment epoch; sequence advances once per presented view, including gaps.
// Camera-only reprojection is unsafe for independently moving geometry unless
// the host invalidates this revision. Motion mode needs a certified per-pixel
// correspondence and unchanged relevant AO transport (or reactive rejection).
struct HybridAoTemporalSettings {
 bool enabled{},staticGeometryCertified{},motionGeometryCertified{};
 uint64_t world{},camera{},epoch{},sceneRevision{},sequence{},memoryBudget{},workBudget{};
 float worldTolerance{0.15f},normalThreshold{0.9f},historyWeight{0.85f},minConfidence{0.5f};
 uint32_t maxFrames{16};
 bool reactiveGeometryCertified{}; // camera-only reprojection outside changed source support
 bool valid()const{
  return enabled&&(unsigned(staticGeometryCertified)+unsigned(motionGeometryCertified)+unsigned(reactiveGeometryCertified)==1)&&world&&camera&&epoch&&sceneRevision&&sequence&&
   memoryBudget>=3*80&&workBudget>=10&&worldTolerance>0&&worldTolerance<=1e6&&
   normalThreshold>=0&&normalThreshold<=1&&historyWeight>=0&&historyWeight<1&&
   minConfidence>0&&minConfidence<=1&&maxFrames>=1&&maxFrames<=64;
 }
};
// GPU-authored per LOW receiver pixel, matching the exact receiver center.
// identity: persistent entity ID low/high, stable surface/primitive ID,
// nonzero generation. The same identity is required across history frames.
// previousPosition.w=1 and previousNormal.w=1 certify the preceding surface
// correspondence and locally compatible AO transport; 0 rejects reuse (new,
// occluded, reactive or changed occluders). Previous normal is in world space.
// A valid current identity can still seed history when previous data is absent.
struct alignas(16) HybridAoMotionGuide {
 float previousPosition[4],previousNormal[4];
 uint32_t identity[4];
};
static_assert(sizeof(HybridAoMotionGuide)==48);
struct HybridAoMotionInput {
 HybridLightingBuffer guides{};
 uint64_t world{},camera{},epoch{},sceneRevision{},sequence{},previousSequence{};
 uint32_t width{},height{},fullWidth{},fullHeight{};
 bool certified{};
 bool matches(const HybridAoTemporalSettings& s,uint32_t w,uint32_t h,
              uint32_t fw,uint32_t fh) const {
  uint64_t n=uint64_t(w)*h;
  return certified&&s.motionGeometryCertified&&guides.handle.valid()&&n&&n<=guides.bytes/48&&
   world==s.world&&camera==s.camera&&epoch==s.epoch&&sceneRevision==s.sceneRevision&&
   sequence==s.sequence&&sequence!=0&&previousSequence==sequence-1&&
   width==w&&height==h&&fullWidth==fw&&fullHeight==fh;
 }
};
// The first two float4s are exactly the weighted AO result ABI. The next
// two are the geometry guide + age. Visibility.x/bent normal are filtered
// estimates; y/z/w remain CURRENT-frame evidence, never accumulated proof.
struct alignas(16) HybridAoHistoryPixel {
 HybridAoWeightedResult ao;
 float positionAge[4],normal[4];
 uint32_t identity[4];
};
static_assert(sizeof(HybridAoHistoryPixel)==80);
struct alignas(16) HybridAoTemporalUniforms {
 float previousViewProjection[16];
 uint32_t extent[4]; // low w,h, previous valid, flip Y
 float settings[4]; // distance, normal, blend, minimum confidence
 uint32_t control[4]; // max age, zero-to-one clip, motion mode, reactive box count
 float reactiveLo[kHybridAoReactiveBoxes][4]{};
 float reactiveHi[kHybridAoReactiveBoxes][4]{};
 uint32_t gpuControl[4]{}; // extra pose-bounds trailer present, reserved
};
static_assert(kHybridAoReactiveBoxes==8&&kHybridAoPoseHistoryBoxes==4&&sizeof(HybridAoTemporalUniforms)==384);
inline constexpr char hybridAoTemporalFunctions[]=R"S(
bool aoValid(vec4 a,float minConfidence){
 return a.x>=0.0&&a.x<=1.0&&a.y>=minConfidence&&a.y<=1.0&&a.z>=0.0&&a.z<=a.w&&a.w<=1.0;
}
bool guideValid(Receiver r){
 float l=length(r.normalBias.xyz);
 return r.positionRadius.w>0.0&&r.positionRadius.w<=1e6&&l>0.99&&l<1.01&&
 abs(r.positionRadius.x)<=1e6&&abs(r.positionRadius.y)<=1e6&&abs(r.positionRadius.z)<=1e6;
}
bool identityValid(uvec4 v){return (v.x!=0u||v.y!=0u)&&v.w!=0u;}
bool sameIdentity(uvec4 a,uvec4 b){return a.x==b.x&&a.y==b.y&&a.z==b.z&&a.w==b.w;}
bool previousGuideValid(Motion m){
 float l=length(m.previousNormal.xyz);
 return m.previousPosition.w==1.0&&m.previousNormal.w==1.0&&l>0.99&&l<1.01&&
 abs(m.previousPosition.x)<=1e6&&abs(m.previousPosition.y)<=1e6&&abs(m.previousPosition.z)<=1e6;
}
bool inReactiveBox(vec3 p,vec3 lo,vec3 hi){
 return p.x>=lo.x&&p.x<=hi.x&&p.y>=lo.y&&p.y<=hi.y&&p.z>=lo.z&&p.z<=hi.z;
}
bool inPoseSupport(vec3 p,History h){
 // Empty is explicit. Any malformed/unknown GPU bound rejects history.
 if(h.positionAge.w==0.0)return false;
 if(h.positionAge.w!=1.0||h.normal.w!=1.0)return true;
 for(uint k=0u;k<3u;++k)
  if(!(h.positionAge[k]<=h.normal[k]&&abs(h.positionAge[k])<=2000000.0&&abs(h.normal[k])<=2000000.0))return true;
 return inReactiveBox(p,h.positionAge.xyz,h.normal.xyz);
}
bool closeGuide(vec3 a,vec3 an,vec3 b,vec3 bn,vec4 s){
 vec3 d=b-a;
 float nd=dot(an,bn);
 return length(d)<=s.x&&nd>=s.y&&max(abs(dot(d,an)),abs(dot(d,bn)))<=s.x*0.25;
}
)S";
inline constexpr char hybridAoTemporalBody[]=R"S(
 if(i>=extent.x*extent.y)return;
 Ao a=current[i];Receiver r=receivers[i];
 History outH;outH.ao=a;outH.positionAge=vec4(0.0);outH.normal=vec4(0.0);outH.identity=uvec4(0u);
 if(!guideValid(r)||!aoValid(a.visibility,settings.w)){outputHistory[i]=outH;return;}
 vec3 pos=r.positionRadius.xyz,n=normalize(r.normalBias.xyz);
 vec3 priorPos=pos,priorNormal=n;bool correspondence=true;
 if(control.z==1u){
  Motion m=motion[i];
  if(!identityValid(m.identity)){outputHistory[i]=outH;return;}
  outH.identity=m.identity;correspondence=previousGuideValid(m);
  if(correspondence){priorPos=m.previousPosition.xyz;priorNormal=normalize(m.previousNormal.xyz);}
 }
 outH.positionAge=vec4(pos,1.0);outH.normal=vec4(n,1.0);
 // Motion of a nearby OCCLUDER can invalidate history even when the
 // receiver has not moved. Keep current evidence and seed fresh age.
 for(uint k=0u;k<control.w;++k)
  if(inReactiveBox(pos,REACTIVE_LO(k).xyz,REACTIVE_HI(k).xyz))correspondence=false;
 if(gpuControl.x==1u&&extent.z==1u){
  uint trailer=extent.x*extent.y;
  for(uint k=0u;k<4u;++k)
   if(inPoseSupport(pos,outputHistory[trailer+k])||inPoseSupport(pos,previous[trailer+k]))correspondence=false;
 }
 if(extent.z==1u&&correspondence){
  vec4 clip=previousViewProjection*vec4(priorPos,1.0);
  if(clip.w>1e-8){
   vec3 ndc=clip.xyz/clip.w;
   if(extent.w==1u)ndc.y=-ndc.y;
   vec2 uv=ndc.xy*0.5+vec2(0.5);
   if(uv.x>=0.0&&uv.x<1.0&&uv.y>=0.0&&uv.y<1.0&&ndc.z>=(control.y==1u?0.0:-1.0)&&ndc.z<=1.0){
    uvec2 j=min(uvec2(uv*vec2(extent.xy)),extent.xy-uvec2(1u));
    History h=previous[j.y*extent.x+j.x];
    bool priorStable=true;
    for(uint k=0u;k<control.w;++k)
     if(inReactiveBox(h.positionAge.xyz,REACTIVE_LO(k).xyz,REACTIVE_HI(k).xyz))priorStable=false;
    if(gpuControl.x==1u){
     uint trailer=extent.x*extent.y;
     for(uint k=0u;k<4u;++k)
      if(inPoseSupport(h.positionAge.xyz,outputHistory[trailer+k])||
         inPoseSupport(h.positionAge.xyz,previous[trailer+k]))priorStable=false;
    }
    if(priorStable&&h.positionAge.w>=1.0&&h.positionAge.w<=float(control.x)&&h.normal.w==1.0&&
       aoValid(h.ao.visibility,settings.w)&&(control.z==0u||sameIdentity(outH.identity,h.identity))&&
       closeGuide(priorPos,priorNormal,h.positionAge.xyz,h.normal.xyz,settings)){
     float lo=a.visibility.x,hi=lo;
     for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
      int x=int(i%extent.x)+dx,y=int(i/extent.x)+dy;
      if(x<0||y<0||x>=int(extent.x)||y>=int(extent.y))continue;
      uint k=uint(y)*extent.x+uint(x);Receiver q=receivers[k];Ao v=current[k];
      if(control.z==1u&&!sameIdentity(outH.identity,motion[k].identity))continue;
      if(guideValid(q)&&aoValid(v.visibility,settings.w)&&closeGuide(pos,n,q.positionRadius.xyz,normalize(q.normalBias.xyz),settings)){
       lo=min(lo,v.visibility.x);hi=max(hi,v.visibility.x);
      }
     }
     float w=min(settings.z,h.positionAge.w/(h.positionAge.w+1.0))*min(a.visibility.y,h.ao.visibility.y);
     outH.ao.visibility.x=mix(a.visibility.x,clamp(h.ao.visibility.x,lo,hi),w);
     vec3 cb=a.bentNormal.xyz,pb=h.ao.bentNormal.xyz;
     float cl=length(cb),pl=length(pb);
     // Bent directions are world-space: without certified frame transport,
     // independently moving surfaces must keep the CURRENT bent normal.
     if(control.z==0u&&cl>0.99&&cl<1.01&&pl>0.99&&pl<1.01&&dot(cb,n)>0.0&&dot(pb,n)>0.0&&dot(cb,pb)>0.0){
      vec3 b=mix(cb,pb,w);if(length(b)>1e-6)outH.ao.bentNormal.xyz=normalize(b);
     }
     outH.positionAge.w=min(h.positionAge.w+1.0,float(control.x));
    }
   }
  }
 }
 outputHistory[i]=outH;
)S";
inline std::string hybridAoTemporalGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Ao{vec4 visibility,bentNormal;};
struct Receiver{vec4 positionRadius,normalBias,settings;};
struct History{Ao ao;vec4 positionAge,normal;uvec4 identity;};
struct Motion{vec4 previousPosition,previousNormal;uvec4 identity;};
layout(std430,binding=0) readonly buffer A{Ao current[];};
layout(std430,binding=1) readonly buffer B{Receiver receivers[];};
layout(std430,binding=2) readonly buffer C{History previous[];};
layout(std430,binding=3) buffer D{History outputHistory[];};
layout(std430,binding=4) readonly buffer E{Motion motion[];};
layout(std140,binding=8) uniform Params{mat4 previousViewProjection;uvec4 extent;vec4 settings;uvec4 control;vec4 reactiveLo[8];vec4 reactiveHi[8];uvec4 gpuControl;};
#define REACTIVE_LO(k) reactiveLo[k]
#define REACTIVE_HI(k) reactiveHi[k]
)S")+hybridAoTemporalFunctions+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridAoTemporalBody+"}";
}
inline std::string hybridAoTemporalMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
 #define uvec2 uint2
#define uvec4 uint4
struct Ao{float4 visibility,bentNormal;};
struct Receiver{float4 positionRadius,normalBias,settings;};
struct History{Ao ao;float4 positionAge,normal;uint4 identity;};
struct Motion{float4 previousPosition,previousNormal;uint4 identity;};
struct Params{float4x4 previousViewProjection;uint4 extent;float4 settings;uint4 control;float4 reactiveLo[8];float4 reactiveHi[8];uint4 gpuControl;};
#define REACTIVE_LO(k) p.reactiveLo[k]
#define REACTIVE_HI(k) p.reactiveHi[k]
)S"))+hybridAoTemporalFunctions+AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device Ao* current [[buffer(0)]],const device Receiver* receivers [[buffer(1)]],
 const device History* previous [[buffer(2)]],device History* outputHistory [[buffer(3)]],
 const device Motion* motion [[buffer(4)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 auto previousViewProjection=p.previousViewProjection;uint4 extent=p.extent,control=p.control,gpuControl=p.gpuControl;float4 settings=p.settings;
)S")+hybridAoTemporalBody+"}";
}
inline gfx::ComputeHandle createHybridAoTemporal(gfx::Device& dev){
 if(!hybridAoComputeBackend(dev,5))return {};
 auto g=hybridAoTemporalGLSL(),m=hybridAoTemporalMetal();gfx::ComputeDesc d{};
 d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid AO temporal reprojection";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;return createHybridAoPortableCompute(dev,d,31u,0u);
}
inline bool dispatchHybridAoTemporal(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer raw,HybridLightingBuffer receivers,
 HybridLightingBuffer prev,HybridLightingBuffer out,const HybridAoTemporalUniforms& u,uint64_t budget,
 HybridLightingBuffer motion={}){
 const uint64_t n=uint64_t(u.extent[0])*u.extent[1];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>UINT32_MAX/4||
  u.control[3]>kHybridAoReactiveBoxes||u.gpuControl[0]>1||
  u.gpuControl[1]||u.gpuControl[2]||u.gpuControl[3]||
  (u.control[2]&&(u.control[3]||u.gpuControl[0]))||n>budget/(10+2ull*u.control[3]+uint64_t(kHybridAoPoseHistoryMembershipWork)*u.gpuControl[0])||
  u.extent[0]>16384||u.extent[1]>16384||u.extent[2]>1||u.extent[3]>1||u.control[1]>1||u.control[2]>1||
  !u.control[0]||u.control[0]>64||!(u.settings[0]>0&&u.settings[0]<=1e6&&u.settings[1]>=0&&u.settings[1]<=1&&
  u.settings[2]>=0&&u.settings[2]<1&&u.settings[3]>0&&u.settings[3]<=1))return false;
 for(float x:u.previousViewProjection)if(!std::isfinite(x))return false;
 for(uint32_t i=0;i<u.control[3];++i){
  HybridAoReactiveBox box{};
  std::copy_n(u.reactiveLo[i],3,box.lo.begin());std::copy_n(u.reactiveHi[i],3,box.hi.begin());
  if(!box.valid())return false;
 }
 HybridLightingBuffer b[]={raw,receivers,prev,out};uint64_t stride[]={32,48,80,80};
 for(unsigned i=0;i<4;++i){
  const uint64_t records=n+(i>=2?kHybridAoPoseHistoryBoxes*u.gpuControl[0]:0u);
  if(!b[i].handle.valid()||records>b[i].bytes/stride[i])return false;
  if(i>=2&&u.gpuControl[0]){gfx::BufferInfo info{};if(!dev.bufferInfo(b[i].handle,info)||records>info.logicalBytes/80)return false;}
  for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;
 }
 if(u.control[2]){
  if(!motion.handle.valid()||n>motion.bytes/48)return false;
  for(const auto& v:b)if(v.handle.id==motion.handle.id)return false;
  gfx::BufferInfo info{};
  if(!dev.bufferInfo(motion.handle,info)||n>info.logicalBytes/48)return false;
 }else motion=receivers; // statically unused binding in camera-only mode
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<4;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeBuffer(4,motion.handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
struct HybridAoTemporalResult {bool encoded{},historyUsed{},consumed{};};
// Bounded per-view GPU history. Four views, three slots per view. Reuse
// never overwrites a slot before its last read/write fence completes.
// Reading immediately preceding GPU-authored history on the same ordered
// queue is safe (RHI Metal encoder order / Vulkan compute memory barriers).
// No CPU waits, CPU readback or cross-device use.
class HybridAoTemporalOwner {
 struct Slot{HybridLightingBuffer buffer{};uint64_t fence{};};
 struct Entry{
  Slot slots[3]{};
  HybridAoTemporalSettings settings{};
  HybridAoViewRequest request{};
  uint64_t tableRevision{},lastSequence{},bytes{};
  uint32_t traceSource{};
  uint32_t fullW{},fullH{},flip{},zeroToOne{},active{};
  float viewProjection[16]{};
  bool valid{},allocated{},quarantined{},gpuBounds{};
 };
 std::array<Entry,4> entries_{};
 gfx::Device* device_{};
 gfx::ComputeHandle pipeline_{},poseBoundsPipeline_{};
 bool busy_{},quarantined_{};
 static bool sameRequest(const HybridAoViewRequest& a,const HybridAoViewRequest& b){
  return a.width==b.width&&a.height==b.height&&a.samples==b.samples&&a.radius==b.radius&&a.bias==b.bias&&
   a.epsilon==b.epsilon&&a.clearDepth==b.clearDepth&&a.distanceError==b.distanceError&&a.tolerance==b.tolerance&&
   a.completeCoverage==b.completeCoverage&&a.certifiedMaterialRecords==b.certifiedMaterialRecords;
 }
 static bool sameSettings(const HybridAoTemporalSettings& a,const HybridAoTemporalSettings& b){
  return a.world==b.world&&a.camera==b.camera&&a.epoch==b.epoch&&a.sceneRevision==b.sceneRevision&&
   a.staticGeometryCertified==b.staticGeometryCertified&&a.motionGeometryCertified==b.motionGeometryCertified&&
    a.reactiveGeometryCertified==b.reactiveGeometryCertified&&
   a.worldTolerance==b.worldTolerance&&a.normalThreshold==b.normalThreshold&&a.historyWeight==b.historyWeight&&
   a.minConfidence==b.minConfidence&&a.maxFrames==b.maxFrames;
 }
 static bool retireable(const Entry& e,uint64_t completed){
  if(e.quarantined)return false;
  for(const auto& s:e.slots)if(s.fence>completed)return false;
  return true;
 }
 void release(Entry& e){
  if(device_)for(auto& s:e.slots)if(s.buffer.handle.valid())device_->destroyBuffer(s.buffer.handle);
  e={};
 }
public:
 HybridAoTemporalOwner()=default;
 HybridAoTemporalOwner(const HybridAoTemporalOwner&)=delete;
 HybridAoTemporalOwner& operator=(const HybridAoTemporalOwner&)=delete;
 uint64_t bytes()const{uint64_t n=0;for(const auto& e:entries_)n+=e.bytes;return n;}
 void invalidate(uint64_t world,uint64_t camera){
  for(auto& e:entries_)if(e.settings.world==world&&e.settings.camera==camera)e.valid=false;
 }
 template<class Consumer>
 HybridAoTemporalResult run(gfx::Device& dev,HybridLightingBuffer raw,HybridLightingBuffer receivers,
  const HybridAoViewRequest& request,const HybridAoTemporalSettings& settings,const HybridAoReceiverParams& receiver,
  const float (&viewProjection)[16],uint64_t tableRevision,Consumer&& consume,const HybridAoMotionInput& motion={},uint32_t traceSource=0,const HybridAoReactiveHistory& reactive={},const HybridAoPoseHistoryInput& pose={}){
  HybridAoTemporalResult result{};
  const uint64_t n=uint64_t(request.width)*request.height,completed=dev.gpuCompletedFence(),fence=dev.gpuSubmissionFence();
  if(busy_||quarantined_||(device_&&device_!=&dev))return result;
  const uint64_t poseWork=reactive.gpuBounds?hybridAoPoseHistoryBuildWork(reactive.poseSources):0;
  const uint64_t pixelWork=10+2ull*reactive.count+(reactive.gpuBounds?kHybridAoPoseHistoryMembershipWork:0u);
  const uint64_t records=n+(reactive.gpuBounds?kHybridAoPoseHistoryBoxes:0u);
  if(!settings.valid()||!request.baseValid()||!request.completeCoverage||!tableRevision||traceSource>9||
   !reactive.valid()||settings.reactiveGeometryCertified!=reactive.enabled()||
   (reactive.enabled()&&(!reactive.matches(settings.world,settings.sceneRevision,settings.sequence)||
    tableRevision!=reactive.revision||reactive.halo<double(request.radius)+request.bias+request.epsilon+request.distanceError+settings.worldTolerance))||
   !fence||fence<=completed||!dev.gpuHealthy()||!n||n>UINT32_MAX/80||records>SIZE_MAX/80||records>settings.memoryBudget/(3*80)||
   (reactive.gpuBounds&&(!pose.matches(reactive,fence)||traceSource!=5))||
   (settings.motionGeometryCertified&&!motion.matches(settings,request.width,request.height,receiver.dimensions[2],receiver.dimensions[3]))||
   poseWork>settings.workBudget||n>(settings.workBudget-poseWork)/pixelWork||request.width!=receiver.dimensions[0]||request.height!=receiver.dimensions[1]||
   !raw.handle.valid()||!receivers.handle.valid()||n>raw.bytes/32||n>receivers.bytes/48){invalidate(settings.world,settings.camera);return result;}
  for(float x:viewProjection)if(!std::isfinite(x)){invalidate(settings.world,settings.camera);return result;}
  device_=&dev;
  if(!pipeline_.valid())pipeline_=createHybridAoTemporal(dev);
  if(!pipeline_.valid()){invalidate(settings.world,settings.camera);return result;}
  if(reactive.gpuBounds&&!poseBoundsPipeline_.valid())poseBoundsPipeline_=createHybridAoPoseHistoryBounds(dev);
  if(reactive.gpuBounds&&!poseBoundsPipeline_.valid()){invalidate(settings.world,settings.camera);return result;}
  const uint64_t need=records*3*80;
  Entry* e=nullptr;
  for(auto& v:entries_)if(v.allocated&&v.settings.world==settings.world&&v.settings.camera==settings.camera){e=&v;break;}
  if(e&&e->quarantined)return result;
  if(e&&(e->request.width!=request.width||e->request.height!=request.height||e->gpuBounds!=reactive.gpuBounds)){
   e->valid=false;if(!retireable(*e,completed))return result;release(*e);
  }
  for(auto& v:entries_)if(&v!=e&&v.allocated&&retireable(v,completed)&&
   (bytes()>settings.memoryBudget||((!e||!e->allocated)&&need>settings.memoryBudget-bytes())))release(v);
  if(bytes()>settings.memoryBudget){if(e)e->valid=false;return result;}
  if(!e)for(auto& v:entries_)if(!v.allocated){e=&v;break;}
  if(!e)for(auto& v:entries_)if(retireable(v,completed)&&(!e||v.lastSequence<e->lastSequence))e=&v;
  if(!e)return result;
  if(e->allocated&&(e->settings.world!=settings.world||e->settings.camera!=settings.camera))release(*e);
  if(!e->allocated){
   if(need>settings.memoryBudget-bytes())return result;
   e->allocated=true;e->bytes=need;e->settings=settings;e->request=request;e->gpuBounds=reactive.gpuBounds;
   gfx::BufferDesc d{};d.type=gfx::BufferType::Storage;d.usage=gfx::Usage::Dynamic;
   d.size=size_t(records*80);d.label="Native AO temporal history";
   for(auto& s:e->slots){s.buffer={dev.createBuffer(d),records*80};if(!s.buffer.handle.valid()){e->quarantined=true;return result;}}
  }
  bool history=e->valid&&e->lastSequence!=UINT64_MAX&&settings.sequence==e->lastSequence+1&&
   sameSettings(e->settings,settings)&&sameRequest(e->request,request)&&e->tableRevision==tableRevision&&e->traceSource==traceSource&&
   (!reactive.enabled()||reactive.previousSequence==e->lastSequence)&&
   e->fullW==receiver.dimensions[2]&&e->fullH==receiver.dimensions[3]&&e->flip==receiver.flags[0]&&e->zeroToOne==receiver.flags[1]&&
   e->slots[e->active].fence<=fence;
  unsigned target=3;
  for(unsigned k=0;k<3;++k)if(k!=e->active&&e->slots[k].fence<=completed){target=k;break;}
  if(target==3&&!history&&e->slots[e->active].fence<=completed)target=e->active;
  if(target==3){e->valid=false;return result;}
  const unsigned prev=target!=e->active?e->active:(target+1)%3;
  HybridAoTemporalUniforms u{};
  if(history)std::memcpy(u.previousViewProjection,e->viewProjection,sizeof u.previousViewProjection);
  u.extent[0]=request.width;u.extent[1]=request.height;u.extent[2]=history?1u:0u;u.extent[3]=receiver.flags[0];
  u.settings[0]=settings.worldTolerance;u.settings[1]=settings.normalThreshold;u.settings[2]=settings.historyWeight;u.settings[3]=settings.minConfidence;
  u.control[0]=settings.maxFrames;u.control[1]=receiver.flags[1];u.control[2]=settings.motionGeometryCertified?1u:0u;
  u.control[3]=reactive.count;u.gpuControl[0]=reactive.gpuBounds?1u:0u;
  for(uint32_t i=0;i<reactive.count;++i){
   std::copy_n(reactive.boxes[i].lo.begin(),3,u.reactiveLo[i]);
   std::copy_n(reactive.boxes[i].hi.begin(),3,u.reactiveHi[i]);
  }
  // Even a partially encoded pass can touch bindings; retain both slots.
  busy_=true;
  e->slots[prev].fence=std::max(e->slots[prev].fence,fence);e->slots[target].fence=fence;e->valid=false;
  try{
   // Record CURRENT occupied support before any temporal read. Old support
   // remains in the previous consumed slot, even if the actor despawned or
   // the geometry arena has already retired/refit its previous TLAS leaf.
   const bool bounded=!reactive.gpuBounds||encodeHybridAoPoseHistoryBounds(
       dev,poseBoundsPipeline_,pose,reactive,e->slots[target].buffer,uint32_t(n));
   if(bounded)result.encoded=dispatchHybridAoTemporal(dev,pipeline_,raw,receivers,e->slots[prev].buffer,e->slots[target].buffer,u,settings.workBudget-poseWork,motion.guides);
   result.historyUsed=result.encoded&&history;
   if(result.encoded){
    // The trailers are not AO pixels. Expose precisely the original ABI
    // to the compositor, never the additional metadata records.
    auto pixels=e->slots[target].buffer;pixels.bytes=n*80;
    result.consumed=consume(pixels);
   }
  }catch(...){result.consumed=false;}
  busy_=false;
  if(dev.gpuSubmissionFence()!=fence||!dev.gpuHealthy()){e->quarantined=quarantined_=true;return result;}
  if(result.encoded&&result.consumed){
   e->active=target;e->valid=true;e->settings=settings;e->request=request;e->lastSequence=settings.sequence;
   e->tableRevision=tableRevision;e->traceSource=traceSource;e->fullW=receiver.dimensions[2];e->fullH=receiver.dimensions[3];e->flip=receiver.flags[0];e->zeroToOne=receiver.flags[1];
   std::memcpy(e->viewProjection,viewProjection,sizeof e->viewProjection);
  }
  return result;
 }
 bool canShutdown(uint64_t completed)const{
  if(busy_||quarantined_)return false;
  for(const auto& e:entries_)if(!retireable(e,completed))return false;
  return true;
 }
 void shutdownAfterGpuIdle(){
  for(auto& e:entries_)release(e);
  if(device_&&pipeline_.valid())device_->destroyCompute(pipeline_);
  if(device_&&poseBoundsPipeline_.valid())device_->destroyCompute(poseBoundsPipeline_);
  pipeline_={};poseBoundsPipeline_={};device_=nullptr;busy_=quarantined_=false;
 }
};
}
