#pragma once
#include "LumaWeaveHybridNativeQuery.h"
#include "RtReflections.h"
#include "RtGeometryShaders.h"
#include "RtTraversalShaders.h"
#include "RtHitShading.h"
namespace aiverse::render::hybrid {
#if defined(__EMSCRIPTEN__)
inline std::string hybridMaterialQueryGLSL(uint32_t){return {};}
inline std::string hybridMaterialQueryMetal(uint32_t){return {};}
#else
inline std::string hybridMaterialQueryGLSL(uint32_t capacity){
 std::string s="#extension GL_EXT_nonuniform_qualifier : require\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_buffer_reference_uvec2 : require\n";
 s+="layout(set=1,binding=0) uniform sampler2D aiverseTextureTable["+std::to_string(capacity)+"];\n";
 s+=R"S(
#define RT_TEXTURE_LOD(i,uv,l) textureLod(aiverseTextureTable[nonuniformEXT(i)],uv,l)
layout(local_size_x=64) in;
layout(binding=17) uniform accelerationStructureEXT scene;
layout(std140,binding=16) uniform Params{vec4 glass;vec4 ao;uvec4 counts;} cb;
)S";
 s+=rt::kRtHitGlsl;s+=rtrefl::kRtGeometryGlsl;s+=rtrefl::kRtTraversalGlsl;
 s+=R"S(
struct Ray{vec4 originMax,directionEpsilon;};struct Hit{vec4 distanceBary;uvec4 status;};
layout(std430,binding=14) readonly buffer Rays{Ray rays[];};
layout(std430,binding=15) writeonly buffer Hits{Hit hits[];};
void main(){
 uint i=gl_GlobalInvocationID.x;if(i>=cb.counts.x)return;
 Ray r=rays[i];Hit h;h.distanceBary=vec4(0);h.status=uvec4(0);
 float l=length(r.directionEpsilon.xyz),e=r.directionEpsilon.w;
 if(l>0.999&&l<1.001&&e>=0&&r.originMax.w>e&&r.originMax.w<=1e6&&all(lessThanEqual(abs(r.originMax.xyz),vec3(1e6)))){
 RtrHit q=rtrTrace(r.originMax.xyz+r.directionEpsilon.xyz*e,r.directionEpsilon.xyz,r.originMax.w-e,cb.counts.y,false);
 if(q.hit){h.distanceBary=vec4(q.t+e,q.bc,0);h.status=uvec4(1,q.custom,q.prim,0);}else h.status.x=2;
 }hits[i]=h;
}
)S";return s;
}
inline std::string hybridMaterialQueryMetal(uint32_t capacity){
 std::string s="#include <metal_stdlib>\n#include <metal_raytracing>\nusing namespace metal;\nusing namespace metal::raytracing;\n#define AIVERSE_TEXTURE_TABLE_CAPACITY "+std::to_string(capacity)+"\n";
 s+=rt::kRtHitMsl;
 s+=R"S(
#define RTR_TRACE instance_acceleration_structure tlas, const device RtMaterial* materials, const device RtInstance* instances, constant AiverseTextureTable& table, sampler smp, uint2 rtrBounds
#define RTR_TRACE_ARGS tlas,materials,instances,table,smp,rtrBounds
)S";
 s+=rtrefl::kRtGeometryMsl;s+=rtrefl::kRtTraversalMsl;
 s+=R"S(
struct Ray{float4 originMax,directionEpsilon;};struct Hit{float4 distanceBary;uint4 status;};
struct Params{float4 glass,ao;uint4 counts;};
kernel void materialQuery(const device RtMaterial* materials [[buffer(0)]],const device RtInstance* instances [[buffer(1)]],const device Ray* rays [[buffer(2)]],device Hit* hits [[buffer(3)]],constant Params& cb [[buffer(8)]],constant AiverseTextureTable& table [[buffer(10)]],instance_acceleration_structure tlas [[buffer(11)]],uint i [[thread_position_in_grid]]){
 if(i>=cb.counts.x)return;
 constexpr sampler smp(coord::normalized,address::repeat,filter::linear,mip_filter::linear);
 uint2 rtrBounds=uint2(uint(cb.glass.w),uint(cb.ao.w));
 Ray r=rays[i];Hit h;h.distanceBary=float4(0);h.status=uint4(0);
 float l=length(r.directionEpsilon.xyz),e=r.directionEpsilon.w;
 if(l>0.999&&l<1.001&&e>=0&&r.originMax.w>e&&r.originMax.w<=1e6&&all(abs(r.originMax.xyz)<=float3(1e6))){
 RtrHit q=rtrTrace(RTR_TRACE_ARGS,r.originMax.xyz+r.directionEpsilon.xyz*e,r.directionEpsilon.xyz,r.originMax.w-e,cb.counts.y,false);
 if(q.hit){h.distanceBary=float4(q.t+e,q.bc,0);h.status=uint4(1,q.custom,q.prim,0);}else h.status.x=2;
 }hits[i]=h;
}
)S";return s;
}
#endif

struct alignas(16) HybridMaterialQueryParams{float glass[4],ao[4];uint32_t counts[4];};
inline gfx::ComputeHandle createHybridMaterialQuery(gfx::Device& dev,uint32_t capacity){
#if defined(__EMSCRIPTEN__)
 (void)dev;(void)capacity;return {};
#else
 if(!dev.gpuHealthy()||!dev.supportsCompute()||!dev.info().rayTracing||!capacity)return {};
 auto caps=dev.textureTableCaps();if(!caps.supported||capacity>caps.maxTextures)return {};
 auto g=hybridMaterialQueryGLSL(capacity),m=hybridMaterialQueryMetal(capacity);
 gfx::ComputeDesc d{};d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid material query";d.vulkanLayout=gfx::VulkanComputeLayout::TextureResourcesRayQuery;d.textureTableCapacity=capacity;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
#endif
}
inline bool dispatchHybridMaterialQuery(gfx::Device& dev,gfx::ComputeHandle p,const RtFrameResources& scene,HybridLightingBuffer rays,HybridLightingBuffer hits,uint32_t count,uint64_t budget){
 if(!p.valid()||!scene.available||!scene.tlas.valid()||!scene.textures.valid()||!scene.materials.valid()||!scene.instances.valid()||!scene.instanceRecords||!scene.materialRecords||scene.instanceRecords>16777216u||scene.materialRecords>16777216u||!count||count>budget||!rays.handle.valid()||!hits.handle.valid()||rays.handle.id==hits.handle.id||count>rays.bytes/32||count>hits.bytes/32||hits.handle.id==scene.materials.id||hits.handle.id==scene.instances.id)return false;
 bool metal=dev.info().backend==gfx::Backend::Metal;
 if(!dev.gpuHealthy()||!dev.info().rayTracing||(!metal&&dev.info().backend!=gfx::Backend::Vulkan)||!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,scene.materials);dev.setComputeBuffer(1,scene.instances);dev.setComputeBuffer(2,rays.handle);dev.setComputeBuffer(3,hits.handle);
 HybridMaterialQueryParams u{};u.glass[3]=float(scene.instanceRecords);u.ao[3]=float(scene.materialRecords);u.counts[0]=count;u.counts[1]=5;
 dev.setComputeUniforms(&u,sizeof u);
 return dev.bindComputeTextureTable(scene.textures)&&dev.bindComputeAccel(metal?1:0,scene.tlas)&&dev.useComputeBuffers(scene.geometry.data(),uint32_t(scene.geometry.size()))&&dev.dispatchChecked(count);
}
// Opaque + cutout mask only. Caller certifies all table records and texture
// indices, residency, coverage and snapshot; skipped invalid records are
// not certified misses. Transmission is excluded. No native frame hook.
}
