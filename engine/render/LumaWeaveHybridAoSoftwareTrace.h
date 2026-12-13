#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoOwner.h"
#include "LumaWeaveHybridAoComputeBackend.h"
#include "LumaWeaveHybridSdfBvh.h"
#include "LumaWeaveHybridAoInstanceAbi.h"
#include "LumaWeaveHybridAoAlphaAbi.h"
#include "LumaWeaveHybridAoAlphaTrace.h"
#include "HybridAoReactiveHistory.h"
#include <algorithm>
#include <cmath>
namespace aiverse::render::hybrid {
// Borrow an immutable existing SdfGpuBvhPacket (SdfBvhUpload or equivalent).
// Host certifies the exact current AO occluder set, two-sided opaque material
// semantics, tree topology/conservative bounds, coordinates and arithmetic
// error. Optional cutout and scalar thin-sheet transmission semantics are
// separately certified; no refractive/volumetric or omitted occluders.
// Scene token is the current view token; revision identifies this snapshot
// across frames. All borrowed buffers must survive the submission fence.
struct HybridAoSoftwareScene {
 HybridLightingBuffer nodes{},triangles{};
 uint32_t nodeCount{},triangleCount{},maxVisits{256};
 uint64_t sceneToken{},revision{};
 float origin[3]{};
 float boundsPadding{},distanceError{},barycentricGuard{1e-5f},parallelGuard{1e-6f};
 bool snapshotCertified{},opaqueTwoSided{},completeCoverage{},numericsCertified{};
 uint64_t submissionFence{}; // nonzero for a managed SDF BVH borrow
 uint32_t historySource{1}; // 1 external/shared upload, 2 CPU publication ring, 3 GPU build ring, 4 regional BLAS/TLAS, 5 instanced TLAS, 6 regional cutout, 7 instanced cutout, 8 regional transmission, 9 instanced transmission
 uint32_t rootIndex{}; // absolute root in the node arena; zero for flat BVH
 HybridLightingBuffer instances{};
 uint32_t instanceCount{}; // arena extent, zero for non-instanced scenes
 HybridLightingBuffer alphaTriangles{},alphaTexels{};
 uint32_t alphaTexelCount{};
 bool alphaCutoutCertified{},transmissionCertified{};
 float transmissionTolerance{0.02f};
 HybridAoReactiveGpuNodes reactiveNodes{}; // optional same-fence leaf proof; raw AO independent
 // Optional regional publication provenance, independent of arena serial.
 // Required by native-vs-software validation; legacy callers leave zero.
 uint64_t sourceId{},sourceGeometryRevision{};
 bool instanced()const{return historySource==5||historySource==7||historySource==9;}
 bool cutout()const{return historySource>=6&&historySource<=9;}
 bool transmission()const{return historySource==8||historySource==9;}
 uint64_t visitWork()const{return transmission()?kHybridAoTransmissionVisitWork:cutout()?kHybridAoAlphaVisitWork:instanced()?24:10;}
 bool matchesView(uint64_t token,uint64_t fence)const{
  return valid()&&sceneToken==token&&(!submissionFence||submissionFence==fence);
 }
 bool valid()const{
  if((historySource<1||historySource>9)||!snapshotCertified||!opaqueTwoSided||!completeCoverage||!numericsCertified||
   !sceneToken||!revision||!nodes.handle.valid()||!triangles.handle.valid()||nodes.handle.id==triangles.handle.id||
   !nodeCount||!triangleCount||rootIndex>=nodeCount||nodeCount>nodes.bytes/sizeof(SdfGpuNode)||triangleCount>triangles.bytes/sizeof(SdfGpuTriangle)||
   !maxVisits||maxVisits>65536)return false;
  if(transmission()!=transmissionCertified||(transmission()&&!(transmissionTolerance>=0&&transmissionTolerance<=1)))return false;
  if(instanced()){
   if(!submissionFence||!instanceCount||instanceCount>65536||!instances.handle.valid()||instanceCount>instances.bytes/sizeof(HybridAoGpuInstanceRecord)||
      instances.handle.id==nodes.handle.id||instances.handle.id==triangles.handle.id)return false;
  }else if(instanceCount||instances.handle.valid())return false;
  if(cutout()){
   if(!submissionFence||!alphaCutoutCertified||!alphaTriangles.handle.valid()||!alphaTexels.handle.valid()||
      !alphaTexelCount||alphaTexelCount>kHybridAoAlphaMaxTexels||triangleCount>4000000||
      alphaTriangles.bytes<uint64_t(triangleCount)*64||alphaTexels.bytes<uint64_t(alphaTexelCount)*4)return false;
   const gfx::BufferHandle a[]={nodes.handle,triangles.handle,instances.handle,alphaTriangles.handle,alphaTexels.handle};
   for(unsigned i=0;i<5;++i)if(a[i].valid())for(unsigned j=0;j<i;++j)if(a[i].id==a[j].id)return false;
  }else if(alphaCutoutCertified||alphaTexelCount||alphaTriangles.handle.valid()||alphaTexels.handle.valid())return false;
  for(float v:origin)if(!std::isfinite(v)||std::abs(v)>1e6f)return false;
  return boundsPadding>=0&&boundsPadding<=1e6f&&distanceError>=0&&distanceError<=1e6f&&
   barycentricGuard>=0&&barycentricGuard<=0.01f&&parallelGuard>0&&parallelGuard<=0.01f;
 }
};
struct alignas(16) HybridAoSoftwareTraceParams {
 uint32_t counts[4]; // rays, triangles, nodes, max visits
 float originPadding[4]; // BVH local origin xyz; conservative AABB padding
 float settings[4]; // absolute distance error, max interval width, barycentric guard, parallel guard
 uint32_t traversal[4]; // absolute root node, instance capacity, atlas texels, history source
 float transmissionSettings[4]; // visibility/throughput interval tolerance, reserved
};
static_assert(sizeof(HybridAoSoftwareTraceParams)==80);
// Existing SDF BVH node/triangle ABI; AO uses a bounded segment traversal,
// not nearest-point distance generation. Keep unknown on exhausted/invalid
// traversal, on uncertain edges/grazing intersections and at segment ends.
inline constexpr char hybridAoSoftwareTraceBody[]=R"S(
 if(i>=counts.x)return;
 Evidence e;e.distance=vec4(0.0);e.validity=uvec4(0u);outputs[i]=e;
#ifdef AO_NATIVE_PREFIX
 // Explicit branch outcome, not inferred from equal evidence values.
 decisions[i]=0u; // invalid original ray / rejected input
#endif
#ifdef AO_TRANSMISSION
 if(traversal.w!=8u&&traversal.w!=9u)return;
#elif defined(AO_ALPHA_CUTOUT)
 if(traversal.w!=6u&&traversal.w!=7u)return;
#else
 if(traversal.w>=6u)return;
#endif
#ifdef AO_INSTANCED
 if(traversal.w!=5u&&traversal.w!=7u&&traversal.w!=9u)return;
#else
 if(traversal.w==5u||traversal.w==7u||traversal.w==9u)return;
#endif
 Ray r=rays[i];float l=length(r.directionEpsilon.xyz),start=r.directionEpsilon.w,end=r.originMax.w;
 if(!(l>0.999&&l<1.001&&start>=0.0&&end>start&&end<=1e6))return;
 vec3 o=r.originMax.xyz-originPadding.xyz,d=r.directionEpsilon.xyz;
 if(!(abs(o.x)<=1e6&&abs(o.y)<=1e6&&abs(o.z)<=1e6))return;
#ifdef AO_NATIVE_PREFIX
 // Only a conservative software HIT on a strictly shorter segment can
 // certify the original segment's nearest hit. Never accept prefix misses.
 // Hardware distance was merely a hint for choosing the shorter segment.
 Ray pr=prefixRays[i];Evidence pe=prefixEvidence[i];
 float pt=pe.distance.x,cut=pr.originMax.w;
 bool sameRay=pr.directionEpsilon.w==start;
 for(uint k=0u;k<3u;++k)
  sameRay=sameRay&&pr.originMax[k]==r.originMax[k]&&pr.directionEpsilon[k]==r.directionEpsilon[k];
 float margin=2.0*settings.x+0.00001*max(1.0,abs(pt));
 bool attempted=sameRay&&cut>start&&cut<end;
 decisions[i]=attempted?3u:1u; // full fallback with / without prefix attempt
 if(attempted&&pe.validity.x==1u&&pe.validity.y==1u&&
    pe.validity.z==1u&&pe.validity.w==0u&&pt>start&&cut-pt>margin){
  decisions[i]=2u;outputs[i]=pe;return;
 }
 // Unknown, miss, exhausted prefix budget, malformed data or no useful
 // hardware hint: execute the entire original conservative traversal.
#endif
 uint stack[64];uint top=1u,visits=0u;stack[0]=traversal.x;
 bool found=false,uncertain=false;float best=end;
#ifdef AO_TRANSMISSION
 vec2 visibilityInterval=vec2(1.0),throughputInterval=vec2(1.0);uint layers=0u;
#endif
 float dirLength=1.0,localPlaneError=settings.x;
#ifdef AO_INSTANCED
 vec3 worldO=o,worldD=d;bool inInstance=false;uint blasBase=0u;
#endif
 while(top>0u){
#ifdef AO_INSTANCED
  // Finish this BLAS before resuming the pending world-space TLAS stack.
  if(inInstance&&top==blasBase){inInstance=false;o=worldO;d=worldD;dirLength=1.0;localPlaneError=settings.x;}
#endif
  if(visits++>=counts.w)return;
  uint id=stack[--top];if(id>=counts.z)return;
  Node node=nodes[id];float lo=start,hi=end;bool overlap=true;
  for(uint k=0u;k<3u;++k){
   if(!(node.lo[k]<=node.hi[k]&&abs(node.lo[k])<=1000001.0&&abs(node.hi[k])<=1000001.0))return;
   float a=node.lo[k]-originPadding.w,b=node.hi[k]+originPadding.w;
   if(d[k]==0.0){if(o[k]<a||o[k]>b)overlap=false;}
   else{
    float x=(a-o[k])/d[k],y=(b-o[k])/d[k];
    if(!(abs(x)<3.402823e38&&abs(y)<3.402823e38))return;
    lo=max(lo,min(x,y));hi=min(hi,max(x,y));
   }
  }
  if(!overlap||lo>hi)continue;
  uint first=node.links.x,n=node.links.y;
#ifdef AO_INSTANCED
  if(n==0xffffffffu){
   if(inInstance||first>=traversal.y||node.links.z>=counts.z||node.links.z==id||top>=64u)return;
   Instance inst=instances[first];
   if(!(inst.metrics.y==1.0&&inst.metrics.x>=1.0&&inst.metrics.x<=129.0))return;
   vec4 p=vec4(worldO,1.0),v=vec4(worldD,0.0);
   o=vec3(dot(inst.i0,p),dot(inst.i1,p),dot(inst.i2,p));
   d=vec3(dot(inst.i0,v),dot(inst.i1,v),dot(inst.i2,v));
   dirLength=length(d);localPlaneError=settings.x*inst.metrics.x;
   if(!(abs(o.x)<=1e6&&abs(o.y)<=1e6&&abs(o.z)<=1e6&&
      dirLength>=1.0/129.0&&dirLength<=129.0&&localPlaneError>=0.0&&localPlaneError<=1e6))return;
   // Do NOT normalize d: t remains the original world-ray distance even
   // under a nonuniform scale, shear or mirrored affine transform.
   inInstance=true;blasBase=top;stack[top++]=node.links.z;continue;
  }
#endif
  if(n==0u){if(top>62u||node.links.z>=counts.z||node.links.w>=counts.z||node.links.z==node.links.w)return;
   stack[top++]=node.links.z;stack[top++]=node.links.w;continue;}
  if(n>8u||first>=counts.y||n>counts.y-first)return;
#ifdef AO_INSTANCED
  if(!inInstance)return; // a TLAS leaf must reference an instance
#endif
  for(uint j=first;j<first+n;++j){
   Triangle tri=triangles[j];
   // GPU-generated triangles have explicit validity/tag words. CPU SDF
   // packets use their existing ABI and must not be interpreted as tags.
   if(traversal.w>=3u){
    if(tri.a.w!=1.0||tri.b.w!=1.0)return;
#ifndef AO_ALPHA_CUTOUT
    if(tri.c.w!=1.0)return;
#endif
   }
   vec3 a=tri.b.xyz-tri.a.xyz,b=tri.c.xyz-tri.a.xyz,h=cross(d,b);
   vec3 gn=cross(a,b);float area=length(gn),det=dot(a,h);
   if(!(area>0.0&&area<3.402823e38&&abs(det)<3.402823e38))return;
   vec3 s=o-tri.a.xyz;
   // Parallel/near-parallel is unknown only if the segment might approach
   // the triangle plane within the certified numerical margin.
   if(abs(det)<=settings.w*area*dirLength){
    float p0=dot(s+d*start,gn)/area,p1=dot(s+d*end,gn)/area;
    if(!(abs(p0)<3.402823e38&&abs(p1)<3.402823e38))return;
    if((p0<=localPlaneError&&p1>=-localPlaneError)||(p1<=localPlaneError&&p0>=-localPlaneError))uncertain=true;
    continue;
   }
   vec3 q=cross(s,a);float u=dot(s,h)/det,v=dot(d,q)/det,t=dot(b,q)/det;
   if(!(abs(u)<3.402823e38&&abs(v)<3.402823e38&&abs(t)<3.402823e38))return;
   float w=1.0-u-v,g=settings.z,err=settings.x;
   if(u< -g||v< -g||w< -g||t<start-err||t>end+err)continue;
   if(u<=g||v<=g||w<=g||t<start+err||t>end-err){uncertain=true;continue;}
   if(!found||t<best){best=t;found=true;}
  }
 }
 if(uncertain)return;
#ifdef AO_TRANSMISSION
 if(found){
  vec2 f=vec2(max(start,best-settings.x),min(end,best+settings.x))/end;
  f=f*f*(vec2(3.0)-2.0*f);
  visibilityInterval=clamp(visibilityInterval*f+vec2(-1e-5,1e-5),vec2(0.0),vec2(1.0));
  throughputInterval=vec2(0.0);
 }
 float tol=transmissionSettings.x;
 if(!(tol>=0.0&&tol<=1.0&&visibilityInterval.x>=0.0&&visibilityInterval.x<=visibilityInterval.y&&
      visibilityInterval.y<=1.0&&throughputInterval.x>=0.0&&throughputInterval.x<=throughputInterval.y&&
      throughputInterval.y<=1.0&&visibilityInterval.y-visibilityInterval.x<=tol&&
      throughputInterval.y-throughputInterval.x<=tol))return;
 // Explicit fractional evidence: midpoint visibility, conservative lower /
 // upper visibility, midpoint unweighted scalar transmission. Never a
 // certified nearest hit. Weighted resolve must opt in to this ABI mode.
 e.distance=vec4((visibilityInterval.x+visibilityInterval.y)*0.5,visibilityInterval,
                 (throughputInterval.x+throughputInterval.y)*0.5);
 e.validity=uvec4(1u,2u,1u,0u);
#else
 if(found){
  float lo=max(start,best-settings.x),hi=min(end,best+settings.x);
  if(hi-lo<=settings.y){e.distance.x=lo+(hi-lo)*0.5;e.validity=uvec4(1u,1u,1u,0u);}
 }else e.validity.x=1u;
#endif
 outputs[i]=e;
)S";
inline std::string hybridAoSoftwareTraceBodyFor(bool alpha){
 std::string body=hybridAoSoftwareTraceBody;
 if(alpha){
  const auto at=body.find("   if(!found||t<best)");
  if(at==std::string::npos)return {};
  body.insert(at,hybridAoAlphaTraceHit);
 }
 return body;
}
inline std::string hybridAoSoftwareTraceGLSL(bool instanced=false,bool alpha=false,bool transmission=false,bool nativePrefix=false){
 if((transmission&&!alpha)||(nativePrefix&&(!instanced||alpha||transmission)))return {};
 const auto body=hybridAoSoftwareTraceBodyFor(alpha);if(body.empty())return {};
 return std::string("#version 450\n")+(instanced?"#define AO_INSTANCED 1\n":"")+
  (alpha?"#define AO_ALPHA_CUTOUT 1\n":"")+(transmission?"#define AO_TRANSMISSION 1\n":"")+
  (nativePrefix?"#define AO_NATIVE_PREFIX 1\n":"")+R"S(
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};struct Node{vec4 lo,hi;uvec4 links;};
struct Ray{vec4 originMax,directionEpsilon;};struct Evidence{vec4 distance;uvec4 validity;};
layout(std430,binding=0) readonly buffer A{Triangle triangles[];};
layout(std430,binding=1) readonly buffer B{Node nodes[];};
layout(std430,binding=2) readonly buffer C{Ray rays[];};
layout(std430,binding=3) writeonly buffer D{Evidence outputs[];};
#ifdef AO_INSTANCED
struct Instance{vec4 i0,i1,i2,metrics;};
layout(std430,binding=4) readonly buffer I{Instance instances[];};
#endif
#ifdef AO_ALPHA_CUTOUT
struct AlphaTriangle{vec4 uv01,uv2Alpha01,alpha2CutoffError;uvec4 page;};
layout(std430,binding=5) readonly buffer AT{AlphaTriangle alphaTriangles[];};
layout(std430,binding=6) readonly buffer AC{uint alphaTexels[];};
#endif
#ifdef AO_NATIVE_PREFIX
layout(std430,binding=5) readonly buffer PR{Ray prefixRays[];};
layout(std430,binding=6) readonly buffer PE{Evidence prefixEvidence[];};
layout(std430,binding=7) writeonly buffer PD{uint decisions[];};
#endif
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 originPadding,settings;uvec4 traversal;vec4 transmissionSettings;};
)S"+(alpha?hybridAoAlphaTraceMath:"")+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+body+"}";
}
inline std::string hybridAoSoftwareTraceMetal(bool instanced=false,bool alpha=false,bool transmission=false,bool nativePrefix=false){
 if((transmission&&!alpha)||(nativePrefix&&(!instanced||alpha||transmission)))return {};
 const auto body=hybridAoSoftwareTraceBodyFor(alpha);if(body.empty())return {};
 return std::string(instanced?"#define AO_INSTANCED 1\n":"")+
  (alpha?"#define AO_ALPHA_CUTOUT 1\n":"")+(transmission?"#define AO_TRANSMISSION 1\n":"")+
  (nativePrefix?"#define AO_NATIVE_PREFIX 1\n":"")+AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Triangle{float4 a,b,c;};struct Node{float4 lo,hi;uint4 links;};
struct Ray{float4 originMax,directionEpsilon;};struct Evidence{float4 distance;uint4 validity;};
struct Params{uint4 counts;float4 originPadding,settings;uint4 traversal;float4 transmissionSettings;};
#ifdef AO_INSTANCED
struct Instance{float4 i0,i1,i2,metrics;};
#endif
#ifdef AO_ALPHA_CUTOUT
struct AlphaTriangle{float4 uv01,uv2Alpha01,alpha2CutoffError;uint4 page;};
#endif
)S")+(alpha?hybridAoAlphaTraceMath:"")+AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device Triangle* triangles [[buffer(0)]],const device Node* nodes [[buffer(1)]],
 const device Ray* rays [[buffer(2)]],device Evidence* outputs [[buffer(3)]],
#ifdef AO_INSTANCED
 const device Instance* instances [[buffer(4)]],
#endif
#ifdef AO_ALPHA_CUTOUT
 const device AlphaTriangle* alphaTriangles [[buffer(5)]],const device uint* alphaTexels [[buffer(6)]],
#endif
#ifdef AO_NATIVE_PREFIX
 const device Ray* prefixRays [[buffer(5)]],const device Evidence* prefixEvidence [[buffer(6)]],
 device uint* decisions [[buffer(7)]],
#endif
 constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts,traversal=p.traversal;float4 originPadding=p.originPadding,settings=p.settings,transmissionSettings=p.transmissionSettings;
)S")+body+"}";
}
inline gfx::ComputeHandle createHybridAoSoftwareTrace(gfx::Device& dev,bool instanced=false,bool alpha=false,bool transmission=false,bool nativePrefix=false){
 if(nativePrefix&&(!instanced||alpha||transmission||!dev.info().rayTracingHardware||
    (dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)))return {};
 if(!hybridAoComputeBackend(dev,4u+(instanced?1u:0u)+(nativePrefix?3u:alpha?2u:0u)))return {};
 auto g=hybridAoSoftwareTraceGLSL(instanced,alpha,transmission,nativePrefix),m=hybridAoSoftwareTraceMetal(instanced,alpha,transmission,nativePrefix);
 if(g.empty()||m.empty())return {};
 gfx::ComputeDesc d{};
 d.glsl=g.c_str();d.msl=m.c_str();d.label=nativePrefix?"LumaWeave native-assisted nearest AO":transmission?(instanced?"LumaWeave instanced transmission BVH AO":"LumaWeave transmission BVH AO"):
  alpha?(instanced?"LumaWeave instanced cutout BVH AO":"LumaWeave cutout BVH AO"):
  instanced?"LumaWeave instanced software BVH AO":"LumaWeave software BVH AO";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;return createHybridAoPortableCompute(dev,d,nativePrefix?255u:hybridAoTraceBufferMask(instanced,alpha));
}
inline bool dispatchHybridAoSoftwareTrace(gfx::Device& dev,gfx::ComputeHandle p,const HybridAoSoftwareScene& s,
 HybridLightingBuffer rays,HybridLightingBuffer output,uint32_t count,float error,float tolerance,uint64_t work,
 HybridLightingBuffer prefixRays={},HybridLightingBuffer prefixEvidence={},HybridLightingBuffer decisions={}){
 const bool nativePrefix=prefixRays.handle.valid()||prefixEvidence.handle.valid()||decisions.handle.valid()||
   prefixRays.bytes||prefixEvidence.bytes||decisions.bytes;
 if(nativePrefix&&(!prefixRays.handle.valid()||!prefixEvidence.handle.valid()||!decisions.handle.valid()||s.historySource!=5||
    !dev.info().rayTracingHardware||s.cutout()||s.transmission()))return false;
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!s.valid()||!count||
  (s.submissionFence&&(s.submissionFence!=dev.gpuSubmissionFence()||s.submissionFence<=dev.gpuCompletedFence()))||
  count>work/(s.visitWork()*s.maxVisits)||!(error>=s.distanceError&&error<=1e6f&&tolerance>=0&&tolerance<=1e6f))return false;
 HybridLightingBuffer b[]={s.triangles,s.nodes,rays,output,s.instances,
  nativePrefix?prefixRays:s.alphaTriangles,nativePrefix?prefixEvidence:s.alphaTexels,decisions};
 const unsigned bindings=nativePrefix?8u:s.cutout()?7u:s.instanced()?5u:4u;
 uint64_t required[]={uint64_t(s.triangleCount)*48,uint64_t(s.nodeCount)*48,uint64_t(count)*32,uint64_t(count)*32,
  uint64_t(s.instanceCount)*64,nativePrefix?uint64_t(count)*32:uint64_t(s.triangleCount)*64,
  nativePrefix?uint64_t(count)*32:uint64_t(s.alphaTexelCount)*4,uint64_t(count)*4};
 for(unsigned i=0;i<bindings;++i){
  if(i==4&&!s.instanced())continue;
  gfx::BufferInfo info{};
  if(!b[i].handle.valid()||b[i].bytes<required[i]||!dev.bufferInfo(b[i].handle,info)||info.logicalBytes<required[i])return false;
  for(unsigned j=0;j<i;++j)if(b[j].handle.valid()&&b[i].handle.id==b[j].handle.id)return false;
 }
 HybridAoSoftwareTraceParams u{{count,s.triangleCount,s.nodeCount,s.maxVisits},
  {s.origin[0],s.origin[1],s.origin[2],s.boundsPadding},{error,tolerance,s.barycentricGuard,s.parallelGuard},{s.rootIndex,s.instanceCount,s.alphaTexelCount,s.historySource},
  {s.transmissionTolerance,0,0,0}};
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<bindings;++i)if(i!=4||s.instanced())dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(count);
}
}
