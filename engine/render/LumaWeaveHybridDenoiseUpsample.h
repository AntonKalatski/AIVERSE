#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAtrous.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridUpsampleGuide {float normalDepth[4];uint32_t identity[4];};
struct alignas(16) HybridUpsampleParams {uint32_t counts[4];float settings[4];};
static_assert(sizeof(HybridUpsampleGuide)==32);
inline constexpr char hybridDenoiseUpsampleBody[]=R"S(
 if(i>=counts.z*counts.w)return;
 Guide c=fullGuides[i];outputs[i]=vec4(0.0);
 float nl=length(c.normalDepth.xyz);
 if(!(nl>0.0&&nl<3.402823e38&&c.normalDepth.w>0.0&&c.normalDepth.w<=1e20))return;
 vec2 p=(vec2(float(i%counts.z),float(i/counts.z))+vec2(0.5))*vec2(float(counts.x)/float(counts.z),float(counts.y)/float(counts.w))-vec2(0.5);
 int bx=int(floor(p.x)),by=int(floor(p.y));
 vec3 sum=vec3(0.0);float total=0.0,coverage=0.0;
 for(int dy=-1;dy<=2;++dy)for(int dx=-1;dx<=2;++dx){
 int x=bx+dx,y=by+dy;
 if(x<0||y<0||x>=int(counts.x)||y>=int(counts.y))continue;
 float spatial=max(0.0,1.0-abs(float(x)-p.x)*0.5)*max(0.0,1.0-abs(float(y)-p.y)*0.5);
 coverage+=spatial;
 uint j=uint(y)*counts.x+uint(x);Guide q=lowGuides[j];vec4 v=values[j];
 bool same=true;for(uint k=0u;k<4u;++k)if(c.identity[k]!=q.identity[k])same=false;
 float ql=length(q.normalDepth.xyz);
 if(!same||!(v.w>0.0&&v.w<=1.0&&ql>0.0&&ql<3.402823e38&&q.normalDepth.w>0.0&&q.normalDepth.w<=1e20))continue;
 bool good=true;for(uint k=0u;k<3u;++k)if(!(v[k]>=0.0&&v[k]<=1e10))good=false;
 if(!good)continue;
 float nd=dot(c.normalDepth.xyz/nl,q.normalDepth.xyz/ql);
 float depth=abs(c.normalDepth.w-q.normalDepth.w)/max(c.normalDepth.w,1e-4);
 if(nd<settings.y||depth>settings.x)continue;
 float w=spatial*v.w*max(nd,0.0)*exp(-depth/settings.x);
 sum+=v.xyz*w;total+=w;
 }
 if(total>1e-6&&coverage>0.0)outputs[i]=vec4(sum/total,min(total/coverage,1.0));
)S";
inline std::string hybridDenoiseUpsampleGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Guide{vec4 normalDepth;uvec4 identity;};
layout(std430,binding=0) readonly buffer A{Guide lowGuides[];};
layout(std430,binding=1) readonly buffer B{Guide fullGuides[];};
layout(std430,binding=2) readonly buffer C{vec4 values[];};
layout(std430,binding=3) writeonly buffer D{vec4 outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridDenoiseUpsampleBody+"}";
}
inline std::string hybridDenoiseUpsampleMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
struct Guide{float4 normalDepth;uint4 identity;};
struct Params{uint4 counts;float4 settings;};
kernel void upsample(const device Guide* lowGuides [[buffer(0)]],const device Guide* fullGuides [[buffer(1)]],const device float4* values [[buffer(2)]],device float4* outputs [[buffer(3)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S"))+hybridDenoiseUpsampleBody+"}";
}
inline gfx::ComputeHandle createHybridDenoiseUpsample(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridDenoiseUpsampleMetal(),g=hybridDenoiseUpsampleGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid denoise upsample";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridDenoiseUpsample(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer low,HybridLightingBuffer full,HybridLightingBuffer values,HybridLightingBuffer output,const HybridUpsampleParams& u,uint64_t budget){
 uint64_t l=uint64_t(u.counts[0])*u.counts[1],n=uint64_t(u.counts[2])*u.counts[3];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!l||!n||l>UINT32_MAX||n>UINT32_MAX||n>budget/16||u.counts[0]>u.counts[2]||u.counts[1]>u.counts[3]||!(u.settings[0]>0&&u.settings[0]<=1&&u.settings[1]>=0&&u.settings[1]<=1))return false;
 for(unsigned i=0;i<4;++i)if(u.counts[i]>16777216u)return false;
 HybridLightingBuffer b[]={low,full,values,output};uint64_t sizes[]={l*32,n*32,l*16,n*16};
 for(unsigned i=0;i<4;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<4;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
// Guides must represent corresponding pixel centers and same identity space.
// Zero confidence means no reconstruction; composition must preserve fallback.
}
