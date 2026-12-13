#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSurfaceMaterials.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridPbrInput {
 float baseFactor[4],emissionMetal[4],roughAoNormalAlpha[4];
 float baseSample[4],ormSample[4],emissionSample[4],normalSample[4];
 float normal[4],tangent[4];
 uint32_t validity[4]; // certified surface, required mask, available mask, reserved
};
struct alignas(16) HybridPbrOutput {
 float baseMetal[4],emissionRoughness[4],normalAo[4],alpha[4];
 uint32_t validity[4];
};
static_assert(sizeof(HybridPbrInput)==160);
static_assert(sizeof(HybridPbrOutput)==80);
inline constexpr char hybridPbrBody[]=R"S(
 if(i>=count)return;
 Input s=inputs[i];Result r;
 r.baseMetal=vec4(0.0);r.emissionRoughness=vec4(0.0);r.normalAo=vec4(0.0);r.alpha=vec4(0.0);r.validity=uvec4(0u);
 bool valid=s.validity.x==1u&&(s.validity.y&~15u)==0u&&(s.validity.y&s.validity.z)==s.validity.y;
 vec4 base=s.baseFactor,orm=vec4(1.0),em=vec4(1.0),nm=vec4(0.5,0.5,1.0,1.0);
 if((s.validity.y&1u)!=0u)base*=s.baseSample;
 if((s.validity.y&2u)!=0u)orm=s.ormSample;
 if((s.validity.y&4u)!=0u)em=s.emissionSample;
 if((s.validity.y&8u)!=0u)nm=s.normalSample;
 for(uint k=0u;k<4u;++k){
  if(!(base[k]>=0.0&&base[k]<=1.0&&orm[k]>=0.0&&orm[k]<=1.0&&nm[k]>=0.0&&nm[k]<=1.0&&em[k]>=0.0&&em[k]<=1e10))valid=false;
 }
 for(uint k=0u;k<3u;++k)if(!(s.emissionMetal[k]>=0.0&&s.emissionMetal[k]<=1e10))valid=false;
 if(!(s.emissionMetal.w>=0.0&&s.emissionMetal.w<=1.0&&s.roughAoNormalAlpha.x>=0.0&&s.roughAoNormalAlpha.x<=1.0&&s.roughAoNormalAlpha.y>=0.0&&s.roughAoNormalAlpha.y<=1.0&&s.roughAoNormalAlpha.z>=0.0&&s.roughAoNormalAlpha.z<=8.0&&s.roughAoNormalAlpha.w>=0.0&&s.roughAoNormalAlpha.w<=1.0))valid=false;
 float nl=length(s.normal.xyz);
 if(valid&&nl>0.0&&nl<3.402823e38){
 vec3 n=s.normal.xyz/nl;
 if((s.validity.y&8u)!=0u){
  vec3 t=s.tangent.xyz-n*dot(n,s.tangent.xyz);float tl=length(t);
  if(!(tl>0.0&&tl<3.402823e38&&abs(s.tangent.w)==1.0)){results[i]=r;return;}
  t/=tl;vec3 b=cross(n,t)*s.tangent.w;
  vec3 local=nm.xyz*2.0-1.0;local.xy*=s.roughAoNormalAlpha.z;
  vec3 mapped=t*local.x+b*local.y+n*local.z;float ml=length(mapped);
  if(!(ml>0.0&&ml<3.402823e38)){results[i]=r;return;}
  n=mapped/ml;
 }
 r.baseMetal=vec4(base.xyz,s.emissionMetal.w*orm.z);
 r.emissionRoughness=vec4(s.emissionMetal.xyz*em.xyz,s.roughAoNormalAlpha.x*orm.y);
 r.normalAo=vec4(n,mix(1.0,orm.x,s.roughAoNormalAlpha.y));
 r.alpha=vec4(base.w,s.roughAoNormalAlpha.w,0.0,0.0);
 r.validity.x=1u;
 }
 results[i]=r;
)S";
inline std::string hybridPbrGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Input{vec4 baseFactor,emissionMetal,roughAoNormalAlpha,baseSample,ormSample,emissionSample,normalSample,normal,tangent;uvec4 validity;};
struct Result{vec4 baseMetal,emissionRoughness,normalAo,alpha;uvec4 validity;};
layout(std430,binding=0) readonly buffer A{Input inputs[];};
layout(std430,binding=1) writeonly buffer B{Result results[];};
layout(std140,binding=8) uniform Params{uint count;uint p0,p1,p2;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridPbrBody+"}";
}
inline std::string hybridPbrMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Input{float4 baseFactor,emissionMetal,roughAoNormalAlpha,baseSample,ormSample,emissionSample,normalSample,normal,tangent;uint4 validity;};
struct Result{float4 baseMetal,emissionRoughness,normalAo,alpha;uint4 validity;};
kernel void evaluatePbr(const device Input* inputs [[buffer(0)]],device Result* results [[buffer(1)]],constant uint4& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.x;
)S"))+hybridPbrBody+"}";
}
inline gfx::ComputeHandle createHybridPbrEvaluate(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridPbrMetal(),g=hybridPbrGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid PBR evaluate";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridPbrEvaluate(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,uint32_t count,uint64_t budget){
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>budget||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||count>in.bytes/sizeof(HybridPbrInput)||count>out.bytes/sizeof(HybridPbrOutput))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);uint32_t u[4]={count,0,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Linear base/emission samples, ORM=occlusion/roughness/metallic.
// Host certifies texture availability, tangent frame and surface identity.
// Alpha is output only; cutout continuation and transmission not implemented.
}
