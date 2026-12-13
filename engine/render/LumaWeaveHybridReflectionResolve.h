#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridReflectionRays.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridReflectionResolveInput {
 float normalRoughness[4],view[4],baseMetal[4],directionPdf[4],radiance[4];
};
static_assert(sizeof(HybridReflectionResolveInput)==80);
inline constexpr char hybridReflectionResolveBody[]=R"S(
 if(i>=count)return;
 Input s=inputs[i];vec4 result=vec4(0.0);
 bool valid=s.directionPdf.w>0.0&&s.directionPdf.w<3.402823e38&&s.radiance.w>0.0&&s.radiance.w<=1.0&&s.normalRoughness.w>=0.0&&s.normalRoughness.w<=1.0;
 for(uint k=0u;k<4u;++k)if(!(s.baseMetal[k]>=0.0&&s.baseMetal[k]<=1.0))valid=false;
 for(uint k=0u;k<3u;++k)if(!(s.radiance[k]>=0.0&&s.radiance[k]<=1e20))valid=false;
 float nl=length(s.normalRoughness.xyz),vl=length(s.view.xyz),ll=length(s.directionPdf.xyz);
 if(valid&&nl>0.0&&nl<3.402823e38&&vl>0.0&&vl<3.402823e38&&ll>0.0&&ll<3.402823e38){
 vec3 n=s.normalRoughness.xyz/nl,v=s.view.xyz/vl,l=s.directionPdf.xyz/ll;
 float nv=dot(n,v),ndotl=dot(n,l);
 if(nv>0.0&&ndotl>0.0&&length(v+l)>0.0){
 vec3 h=normalize(v+l);
 float nh=clamp(dot(n,h),0.0,1.0),vh=clamp(dot(v,h),0.0,1.0);
 float a=max(s.normalRoughness.w*s.normalRoughness.w,0.001),a2=a*a;
 float den=(1.0-nh*nh)+nh*nh*a2;
 float D=a2/(3.14159265359*den*den);
 float gv=ndotl*sqrt(nv*nv*(1.0-a2)+a2);
 float gl=nv*sqrt(ndotl*ndotl*(1.0-a2)+a2);
 vec3 f0=mix(vec3(0.04),s.baseMetal.xyz,s.baseMetal.w);
 vec3 F=f0+(vec3(1.0)-f0)*pow(1.0-vh,5.0);
 float weight=(D*ndotl)/(max(2.0*(gv+gl),1e-12)*s.directionPdf.w);
 result=vec4(min(s.radiance.xyz*F*min(weight,cap),vec3(cap)),s.radiance.w);
 }
 }
 outputs[i]=result;
)S";
inline std::string hybridReflectionResolveGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Input{vec4 normalRoughness,view,baseMetal,directionPdf,radiance;};
layout(std430,binding=0) readonly buffer Inputs{Input inputs[];};
layout(std430,binding=1) writeonly buffer Outputs{vec4 outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x,count=counts.x;float cap=settings.x;
)S")+hybridReflectionResolveBody+"}";
}
inline std::string hybridReflectionResolveMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
struct Input{float4 normalRoughness,view,baseMetal,directionPdf,radiance;};
struct Params{uint4 counts;float4 settings;};
kernel void reflectionResolve(const device Input* inputs [[buffer(0)]],device float4* outputs [[buffer(1)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.counts.x;float cap=p.settings.x;
)S"))+hybridReflectionResolveBody+"}";
}
struct alignas(16) HybridReflectionResolveParams{uint32_t counts[4];float settings[4];};
inline gfx::ComputeHandle createHybridReflectionResolve(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridReflectionResolveMetal(),g=hybridReflectionResolveGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="GGX reflection resolve";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridReflectionResolve(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer in,HybridLightingBuffer out,const HybridReflectionResolveParams& u,uint64_t budget){
 uint32_t n=u.counts[0];float cap=u.settings[0];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!in.handle.valid()||!out.handle.valid()||in.handle.id==out.handle.id||!n||n>budget||n>in.bytes/sizeof(HybridReflectionResolveInput)||n>out.bytes/16||!(cap>0&&cap<=1e10f))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,in.handle);dev.setComputeBuffer(1,out.handle);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(n);
}
// Linear HDR Monte Carlo contribution, not final composited color.
// Clamp introduces bias; zero-PDF samples contribute zero, not resampling.
}
