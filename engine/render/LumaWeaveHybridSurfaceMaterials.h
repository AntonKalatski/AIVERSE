#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridLightingDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridSurfaceMaterial {
 float baseMetal[4],emissionRoughness[4];
 uint32_t identity[4]; // generation low/high, revision low/high
};
struct alignas(16) HybridSurfaceMaterialQuery {
 uint32_t address[4]; // material index, certified nearest hit, reserved
 uint32_t identity[4];
};
struct alignas(16) HybridSurfaceMaterialResult {
 float baseMetal[4],emissionRoughness[4];
 uint32_t validity[4];
};
static_assert(sizeof(HybridSurfaceMaterial)==48);
static_assert(sizeof(HybridSurfaceMaterialQuery)==32);
static_assert(sizeof(HybridSurfaceMaterialResult)==48);
inline constexpr char hybridMaterialBody[]=R"S(
 if(i>=counts.x)return;
 Query q=queries[i];Result r;
 r.baseMetal=vec4(0.0);r.emissionRoughness=vec4(0.0);r.validity=uvec4(0u);
 if(q.address.y==1u&&q.address.x<counts.y&&(q.identity.x!=0u||q.identity.y!=0u)&&(q.identity.z!=0u||q.identity.w!=0u)){
 Material m=materials[q.address.x];
 bool match=m.identity.x==q.identity.x&&m.identity.y==q.identity.y&&m.identity.z==q.identity.z&&m.identity.w==q.identity.w;
 bool valid=true;
 for(uint k=0u;k<4u;++k)if(!(m.baseMetal[k]>=0.0&&m.baseMetal[k]<=1.0))valid=false;
 for(uint k=0u;k<3u;++k)if(!(m.emissionRoughness[k]>=0.0&&m.emissionRoughness[k]<=1e20))valid=false;
 if(!(m.emissionRoughness.w>=0.0&&m.emissionRoughness.w<=1.0))valid=false;
 if(match&&valid){r.baseMetal=m.baseMetal;r.emissionRoughness=m.emissionRoughness;r.validity.x=1u;}
 }
 results[i]=r;
)S";
inline std::string hybridMaterialGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Material{vec4 baseMetal,emissionRoughness;uvec4 identity;};
struct Query{uvec4 address,identity;};
struct Result{vec4 baseMetal,emissionRoughness;uvec4 validity;};
layout(std430,binding=0) readonly buffer Materials{Material materials[];};
layout(std430,binding=1) readonly buffer Queries{Query queries[];};
layout(std430,binding=2) writeonly buffer Results{Result results[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridMaterialBody+"}";
}
inline std::string hybridMaterialMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Material{float4 baseMetal,emissionRoughness;uint4 identity;};
struct Query{uint4 address,identity;};
struct Result{float4 baseMetal,emissionRoughness;uint4 validity;};
kernel void lookupMaterial(const device Material* materials [[buffer(0)]],const device Query* queries [[buffer(1)]],device Result* results [[buffer(2)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"))+hybridMaterialBody+"}";
}
inline gfx::ComputeHandle createHybridMaterialLookup(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridMaterialMetal(),g=hybridMaterialGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid surface materials";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridMaterialLookup(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer materials,HybridLightingBuffer queries,HybridLightingBuffer results,uint32_t count,uint32_t materialCount,uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||!materialCount||count>budget||
 !materials.handle.valid()||!queries.handle.valid()||!results.handle.valid()||
 materials.handle.id==queries.handle.id||materials.handle.id==results.handle.id||queries.handle.id==results.handle.id||
 materialCount>materials.bytes/sizeof(HybridSurfaceMaterial)||count>queries.bytes/sizeof(HybridSurfaceMaterialQuery)||count>results.bytes/sizeof(HybridSurfaceMaterialResult))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,materials.handle);dev.setComputeBuffer(1,queries.handle);dev.setComputeBuffer(2,results.handle);
 uint32_t u[4]={count,materialCount,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Host supplies certified nearest-hit material identity from geometry.
// SDF distance alone cannot establish material identity. Constant PBR
// parameters only; textured surface evaluation requires UV and texture data.
}
