#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoNativeOpaqueOwner.h"
#include "LumaWeaveHybridNativeQuery.h"

namespace aiverse::render::hybrid {
// Dedicated opaque hardware query, no bindless materials/reflection TLAS.
// A globally invalid staged scene emits only unknown candidates, including
// rays nowhere near the malformed primitive. Validity is GPU authored.
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativeOpaqueQueryGLSL[] = "";
#else
inline constexpr char hybridAoNativeOpaqueQueryGLSL[]=R"S(#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x=64) in;
struct Ray{vec4 originMax,directionEpsilon;};
struct Hit{vec4 distanceBary;uvec4 status;};
layout(std430,binding=12) readonly buffer A{Ray rays[];};
layout(std430,binding=13) writeonly buffer B{Hit hits[];};
layout(std430,binding=14) readonly buffer C{uint validity[];};
layout(std140,binding=16) uniform Params{uvec4 counts;};
layout(binding=17) uniform accelerationStructureEXT scene;
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=counts.x)return;
 Hit h;h.distanceBary=vec4(0.0);h.status=uvec4(0u);hits[i]=h;
 if(validity[0]!=1u)return;
 Ray r=rays[i];float l=length(r.directionEpsilon.xyz);
 if(!(l>0.999&&l<1.001&&r.directionEpsilon.w>=0.0&&r.originMax.w>r.directionEpsilon.w&&
      r.originMax.w<=1e6&&all(lessThanEqual(abs(r.originMax.xyz),vec3(1e6)))))return;
 rayQueryEXT q;
 rayQueryInitializeEXT(q,scene,gl_RayFlagsOpaqueEXT,counts.y,r.originMax.xyz,
    r.directionEpsilon.w,r.directionEpsilon.xyz,r.originMax.w);
 while(rayQueryProceedEXT(q)){}
 if(rayQueryGetIntersectionTypeEXT(q,true)==gl_RayQueryCommittedIntersectionTriangleEXT){
  uint instanceId=rayQueryGetIntersectionInstanceCustomIndexEXT(q,true);
  uint primitiveId=rayQueryGetIntersectionPrimitiveIndexEXT(q,true);
  if(instanceId==0u||instanceId>counts.z||primitiveId>=counts.w)return;
  h.distanceBary=vec4(rayQueryGetIntersectionTEXT(q,true),rayQueryGetIntersectionBarycentricsEXT(q,true),0.0);
  h.status=uvec4(1u,instanceId,primitiveId,0u);
 }else h.status.x=2u;
 hits[i]=h;
}
)S";
#endif
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr char hybridAoNativeOpaqueQueryMetal[] = "";
#else
inline constexpr char hybridAoNativeOpaqueQueryMetal[]=R"S(#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace raytracing;
struct Ray{float4 originMax,directionEpsilon;};
struct Hit{float4 distanceBary;uint4 status;};
kernel void cs_main(const device Ray* rays [[buffer(0)]],device Hit* hits [[buffer(1)]],
 const device uint* validity [[buffer(2)]],constant uint4& counts [[buffer(8)]],
 instance_acceleration_structure scene [[buffer(11)]],uint i [[thread_position_in_grid]]){
 if(i>=counts.x)return;
 Hit h;h.distanceBary=float4(0.0);h.status=uint4(0u);hits[i]=h;
 if(validity[0]!=1u)return;
 Ray r=rays[i];float l=length(r.directionEpsilon.xyz);
 if(!(l>0.999&&l<1.001&&r.directionEpsilon.w>=0.0&&r.originMax.w>r.directionEpsilon.w&&
      r.originMax.w<=1e6&&all(abs(r.originMax.xyz)<=float3(1e6))))return;
 ray rr(r.originMax.xyz,r.directionEpsilon.xyz,r.directionEpsilon.w,r.originMax.w);
 intersection_params params;params.assume_geometry_type(geometry_type::triangle);
 intersection_query<triangle_data,instancing> q;q.reset(rr,scene,counts.y,params);
 while(q.next()){if(q.get_candidate_intersection_type()==intersection_type::triangle)q.commit_triangle_intersection();}
 if(q.get_committed_intersection_type()==intersection_type::triangle){
  uint instanceId=q.get_committed_user_instance_id(),primitiveId=q.get_committed_primitive_id();
  if(instanceId==0u||instanceId>counts.z||primitiveId>=counts.w)return;
  h.distanceBary=float4(q.get_committed_distance(),q.get_committed_triangle_barycentric_coord(),0.0);
  h.status=uint4(1u,instanceId,primitiveId,0u);
 }else h.status.x=2u;
 hits[i]=h;
}
)S";
#endif
inline gfx::ComputeHandle createHybridAoNativeOpaqueQuery(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 const auto backend=d.info().backend;
 if(!d.gpuHealthy()||!d.supportsCompute()||!d.info().rayTracing||!d.info().rayTracingHardware||
    (backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan))return {};
 gfx::ComputeDesc desc{};desc.glsl=hybridAoNativeOpaqueQueryGLSL;desc.msl=hybridAoNativeOpaqueQueryMetal;
 desc.label="Native opaque AO guarded hardware candidates";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResourcesRayQuery;
 desc.localSizeX=64;desc.localSizeY=1;return d.createCompute(desc);
#endif
}
inline bool dispatchHybridAoNativeOpaqueQuery(gfx::Device& d,gfx::ComputeHandle pipeline,
 const HybridAoNativeOpaquePublication& scene,uint64_t world,uint64_t token,
 HybridLightingBuffer rays,HybridLightingBuffer hits,uint32_t count,uint64_t workBudget){
 const uint64_t fence=d.gpuSubmissionFence();
 const auto backend=d.info().backend;
 gfx::AccelStructureInfo info{};
 if(!pipeline.valid()||!d.gpuHealthy()||!d.supportsCompute()||!d.info().rayTracing||!d.info().rayTracingHardware||
    (backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)||!count||count>workBudget||fence<=d.gpuCompletedFence()||
    !scene.matches(world,token,fence)||!d.accelInfo(scene.tlas,info)||!info.topLevel||!info.buildFence||info.buildFence>fence||
    (info.state!=gfx::AccelState::Encoded&&info.state!=gfx::AccelState::Built)||info.primitives!=scene.instances||
    !hybridAoNativeCheckBuffer(d,rays,uint64_t(count)*32)||!hybridAoNativeCheckBuffer(d,hits,uint64_t(count)*32)||
    !hybridAoNativeCheckBuffer(d,scene.globalValidity,4))return false;
 const HybridLightingBuffer all[]={rays,hits,scene.globalValidity,scene.validity};
 for(unsigned i=0;i<4;++i)for(unsigned j=0;j<i;++j)if(all[i].handle.id==all[j].handle.id)return false;
 if(!d.beginCompute(pipeline))return false;
 bool encoded=false;
 {
  struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
  d.setComputeBuffer(0,rays.handle);d.setComputeBuffer(1,hits.handle);d.setComputeBuffer(2,scene.globalValidity.handle);
  const uint32_t u[]={count,uint32_t(gfx::kAccelMaskOpaque),scene.instances,scene.triangles};
  d.setComputeUniforms(u,sizeof u);
  encoded=d.bindComputeAccel(backend==gfx::Backend::Metal?1:0,scene.tlas)&&d.dispatchChecked(count);
 }
 return encoded&&d.gpuHealthy()&&d.gpuSubmissionFence()==fence;
}
// Hardware candidate vs the independently conservative software traversal
// of the SAME rays. An accepted candidate copies the software evidence
// exactly (including distance). This is an image/evidence validation path,
// NOT an acceleration claim and NOT an independent native miss proof.
// Unknown reference never becomes known. Known disagreement sets conflict;
// unavailable/invalid native coverage remains unknown. The caller retains
// the independent reference for fallback; no second HDR application.
struct alignas(16) HybridAoNativeOpaqueCompareParams {
 uint32_t counts[4]{}; // rays, instances, unique triangles, reserved
 float settings[4]{}; // distance guard, maximum distance discrepancy, barycentric guard, reserved
};
static_assert(sizeof(HybridAoNativeOpaqueCompareParams)==32);
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativeOpaqueCompareBody[] = "";
#else
inline constexpr char hybridAoNativeOpaqueCompareBody[]=R"S(
 if(i>=counts.x)return;
 Evidence outE;outE.distance=vec4(0.0);outE.validity=uvec4(0u);outputs[i]=outE;
 if(globalValidity[0]!=1u)return;
 Ray r=rays[i];Hit h=hits[i];Evidence ref=reference[i];
 float start=r.directionEpsilon.w,end=r.originMax.w,len=length(r.directionEpsilon.xyz);
 if(!(len>0.999&&len<1.001&&start>=0.0&&end>start&&end<=1e6))return;
 for(uint k=0u;k<3u;++k)if(!(abs(r.originMax[k])<=1e6))return;
 if(ref.validity.x!=1u||ref.validity.w!=0u||ref.validity.y>1u)return;
 bool referenceHit=ref.validity.y==1u;
 if(referenceHit&&(ref.validity.z!=1u||!(ref.distance.x>=start&&ref.distance.x<=end)))return;
 if(!referenceHit&&ref.validity.z!=0u)return;
 if(h.status.w!=0u)return;
 bool agreed=false,comparable=false;
 if(h.status.x==2u&&h.status.y==0u&&h.status.z==0u){
  comparable=true;agreed=!referenceHit;
 }else if(h.status.x==1u&&h.status.y>0u&&h.status.y<=counts.y&&h.status.z<counts.z){
  float t=h.distanceBary.x,u=h.distanceBary.y,v=h.distanceBary.z,w=1.0-u-v;
  // Do not turn boundary or edge candidates into certified evidence.
  if(t>start+settings.x&&t<end-settings.x&&u>settings.z&&v>settings.z&&w>settings.z&&
     u<=1.0&&v<=1.0&&w<=1.0){
   comparable=true;agreed=referenceHit&&abs(t-ref.distance.x)<=settings.y;
  }
 }
 if(agreed)outE=ref;
 else if(comparable)outE.validity.w=1u;
 outputs[i]=outE;
)S";
#endif
inline std::string hybridAoNativeOpaqueCompareGLSL(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Ray{vec4 originMax,directionEpsilon;};
struct Hit{vec4 distanceBary;uvec4 status;};
struct Evidence{vec4 distance;uvec4 validity;};
layout(std430,binding=0) readonly buffer A{Ray rays[];};
layout(std430,binding=1) readonly buffer B{Hit hits[];};
layout(std430,binding=2) readonly buffer C{Evidence reference[];};
layout(std430,binding=3) readonly buffer D{uint globalValidity[];};
layout(std430,binding=4) writeonly buffer E{Evidence outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoNativeOpaqueCompareBody+"}";
#endif
}
inline std::string hybridAoNativeOpaqueCompareMetal(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Ray{float4 originMax,directionEpsilon;};
struct Hit{float4 distanceBary;uint4 status;};
struct Evidence{float4 distance;uint4 validity;};
struct Params{uint4 counts;float4 settings;};
kernel void cs_main(const device Ray* rays [[buffer(0)]],const device Hit* hits [[buffer(1)]],
 const device Evidence* reference [[buffer(2)]],const device uint* globalValidity [[buffer(3)]],
 device Evidence* outputs [[buffer(4)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S")+hybridAoNativeOpaqueCompareBody+"}";
#endif
}
inline gfx::ComputeHandle createHybridAoNativeOpaqueCompare(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 if(!hybridAoComputeBackend(d,5))return {};
 auto g=hybridAoNativeOpaqueCompareGLSL(),m=hybridAoNativeOpaqueCompareMetal();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Native AO software concordance";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,31u);
#endif
}
struct HybridAoNativeOpaqueValidationBuffers {
 HybridLightingBuffer rays{},hits{},reference{},accepted{};
};
inline bool validateHybridAoNativeOpaqueBuffers(gfx::Device& d,const HybridAoNativeOpaquePublication& native,
 const HybridAoSoftwareScene& software,const HybridAoNativeOpaqueValidationBuffers& b,uint32_t count){
 const HybridLightingBuffer all[]={b.rays,b.hits,b.reference,b.accepted,native.globalValidity,native.validity,
                                   software.triangles,software.nodes,software.instances};
 const uint64_t n=uint64_t(count)*32;
 const uint64_t sizes[]={n,n,n,n,4,uint64_t(native.triangles)*4,uint64_t(software.triangleCount)*48,
                        uint64_t(software.nodeCount)*48,uint64_t(software.instanceCount)*64};
 for(unsigned i=0;i<9;++i){
  if(!hybridAoNativeCheckBuffer(d,all[i],sizes[i]))return false;
  for(unsigned j=0;j<i;++j)if(all[i].handle.id==all[j].handle.id)return false;
 }
 return true;
}
inline bool encodeHybridAoNativeOpaqueValidation(gfx::Device& d,
 gfx::ComputeHandle query,gfx::ComputeHandle softwareTrace,gfx::ComputeHandle compare,
 const HybridAoNativeOpaquePublication& native,const HybridAoSoftwareScene& software,uint64_t token,
 const HybridAoNativeOpaqueValidationBuffers& b,uint32_t count,float error,float tolerance,uint64_t workBudget){
 const uint64_t fence=d.gpuSubmissionFence();
 if(!query.valid()||!softwareTrace.valid()||!compare.valid()||!count||
    !native.matches(software.sourceId,token,fence)||software.sourceGeometryRevision!=native.geometryRevision||
    !software.matchesView(token,fence)||software.historySource!=5||software.cutout()||software.transmission()||
    !fence||fence<=d.gpuCompletedFence()||!d.gpuHealthy()||!d.info().rayTracingHardware||
    !(error>=software.distanceError&&error<=1e6f&&tolerance>=0&&tolerance<=1e6f))return false;
 for(float x:software.origin)if(x!=0.f)return false;
 // Logical units: full reference traversal plus query and concordance.
 const uint64_t perRay=software.visitWork()*software.maxVisits;
 if(uint64_t(count)>workBudget/(perRay+2)||
    !validateHybridAoNativeOpaqueBuffers(d,native,software,b,count))return false;
 // Reference remains independently usable if the optional query/comparison
 // fails later. No resource may be released until this fence is complete.
 if(!dispatchHybridAoSoftwareTrace(d,softwareTrace,software,b.rays,b.reference,count,error,tolerance,
       uint64_t(count)*perRay)||!d.gpuHealthy()||d.gpuSubmissionFence()!=fence)return false;
 if(!dispatchHybridAoNativeOpaqueQuery(d,query,native,software.sourceId,token,b.rays,b.hits,count,count))return false;
 HybridAoNativeOpaqueCompareParams u{{count,native.instances,native.triangles,0},
     {error,tolerance,software.barycentricGuard,0}};
 if(!d.beginCompute(compare))return false;
 bool encoded=false;
 {
  struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
  d.setComputeBuffer(0,b.rays.handle);d.setComputeBuffer(1,b.hits.handle);
  d.setComputeBuffer(2,b.reference.handle);d.setComputeBuffer(3,native.globalValidity.handle);
  d.setComputeBuffer(4,b.accepted.handle);d.setComputeUniforms(&u,sizeof u);
  encoded=d.dispatchChecked(count);
 }
 return encoded&&d.gpuHealthy()&&d.gpuSubmissionFence()==fence;
}
}
