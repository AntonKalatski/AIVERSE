#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAttributionBvh.h"
#include "LumaWeaveHybridSurfaceMaterials.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridTriangleMetadata {
 float uv01[4],uv2[4],normal0[4],normal1[4],normal2[4];
 uint32_t entity[4],geometry[4],material[4],materialIdentity[4];
};
struct alignas(16) HybridSurfaceMetadataResult {
 float uvDistance[4],normal[4];
 uint32_t entity[4],geometry[4];
 HybridSurfaceMaterialQuery material;
};
static_assert(sizeof(HybridTriangleMetadata)==144);
static_assert(sizeof(HybridSurfaceMetadataResult)==96);
inline constexpr char hybridMetadataBody[]=R"S(
 if(i>=counts.x)return;
 Hit h=hits[i];Result r;
 r.uvDistance=vec4(0.0);r.normal=vec4(0.0);r.entity=uvec4(0u);r.geometry=uvec4(0u);r.address=uvec4(0u);r.identity=uvec4(0u);
 if(h.status.x==1u&&h.status.y<counts.y){
  Meta m=metadata[h.status.y];float u=h.distanceBary.y,v=h.distanceBary.z,w=1.0-u-v;
  vec2 uv=m.uv01.xy*w+m.uv01.zw*u+m.uv2.xy*v;
  vec3 n=m.normal0.xyz*w+m.normal1.xyz*u+m.normal2.xyz*v;float len=length(n);
  if(u>=0.0&&v>=0.0&&w>=0.0&&h.distanceBary.x>0.0&&h.distanceBary.x<3.402823e38&&
   abs(uv.x)<3.402823e38&&abs(uv.y)<3.402823e38&&len>0.0&&len<3.402823e38){
   r.uvDistance=vec4(uv,h.distanceBary.x,1.0);r.normal=vec4(n/len,0.0);
   r.entity=m.entity;r.geometry=m.geometry;r.address.x=m.material.x;r.identity=m.materialIdentity;
   // Candidate metadata only. Independent certification must set address.y.
  }
 }
 results[i]=r;
)S";
inline std::string hybridMetadataGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Hit{vec4 distanceBary;uvec4 status;};
struct Meta{vec4 uv01,uv2,normal0,normal1,normal2;uvec4 entity,geometry,material,materialIdentity;};
struct Result{vec4 uvDistance,normal;uvec4 entity,geometry,address,identity;};
layout(std430,binding=0) readonly buffer A{Hit hits[];};
layout(std430,binding=1) readonly buffer B{Meta metadata[];};
layout(std430,binding=2) writeonly buffer C{Result results[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridMetadataBody+"}";
}
inline std::string hybridMetadataMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Hit{float4 distanceBary;uint4 status;};
struct Meta{float4 uv01,uv2,normal0,normal1,normal2;uint4 entity,geometry,material,materialIdentity;};
struct Result{float4 uvDistance,normal;uint4 entity,geometry,address,identity;};
kernel void resolveMetadata(const device Hit* hits [[buffer(0)]],const device Meta* metadata [[buffer(1)]],device Result* results [[buffer(2)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"))+hybridMetadataBody+"}";
}
inline gfx::ComputeHandle createHybridMetadata(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridMetadataMetal(),g=hybridMetadataGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Surface metadata";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridMetadata(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer hits,HybridLightingBuffer metadata,HybridLightingBuffer results,uint32_t count,uint32_t triangles,uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||!triangles||count>budget)return false;
 HybridLightingBuffer b[]={hits,metadata,results};uint64_t sizes[]={uint64_t(count)*32,uint64_t(triangles)*144,uint64_t(count)*96};
 for(unsigned i=0;i<3;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,b[i].handle);
 uint32_t u[4]={count,triangles,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Metadata must follow packed BVH triangle order and immutable snapshot.
// Normals are supplied in regional coordinates. No nearest-hit certification.
}
