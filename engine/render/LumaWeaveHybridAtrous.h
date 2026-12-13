#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridTemporal.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAtrousParams {uint32_t counts[4];float settings[4];};
inline constexpr char hybridAtrousBody[]=R"S(
 if(i>=counts.x*counts.y)return;
 History c=guides[i];vec4 center=values[i];outputs[i]=center;
 float nl=length(c.normalDepth.xyz);
 if(!(center.w>0.0&&center.w<=1.0&&nl>0.0&&nl<3.402823e38&&c.normalDepth.w>0.0&&c.normalDepth.w<=1e20))return;
 for(uint k=0u;k<3u;++k)if(!(center[k]>=0.0&&center[k]<=1e10))return;
 if(!(c.moments.x>=0.0&&c.moments.x<=1e10&&c.moments.y>=0.0&&c.moments.y<=1e20))return;
 float variance=max(c.moments.y-c.moments.x*c.moments.x,0.0);
 float sigma=max(settings.z*sqrt(variance),settings.w);
 float lum=dot(center.xyz,vec3(0.2126,0.7152,0.0722));
 vec3 sum=center.xyz;float total=1.0;
 for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx){
 if(dx==0&&dy==0)continue;
 int x=int(i%counts.x)+dx*int(counts.z),y=int(i/counts.x)+dy*int(counts.z);
 if(x<0||y<0||x>=int(counts.x)||y>=int(counts.y))continue;
 uint j=uint(y)*counts.x+uint(x);History q=guides[j];vec4 v=values[j];
 bool same=true;for(uint k=0u;k<4u;++k)if(c.identity[k]!=q.identity[k])same=false;
 float ql=length(q.normalDepth.xyz);
 if(!same||!(v.w>0.0&&v.w<=1.0&&ql>0.0&&ql<3.402823e38&&q.normalDepth.w>0.0&&q.normalDepth.w<=1e20))continue;
 bool good=true;for(uint k=0u;k<3u;++k)if(!(v[k]>=0.0&&v[k]<=1e10))good=false;
 if(!good)continue;
 float nd=max(dot(c.normalDepth.xyz/nl,q.normalDepth.xyz/ql),0.0);
 float depth=abs(c.normalDepth.w-q.normalDepth.w)/max(c.normalDepth.w,1e-4);
 float delta=abs(dot(v.xyz,vec3(0.2126,0.7152,0.0722))-lum);
 float kx=dx==0?1.0:(abs(dx)==1?0.6666667:0.1666667);
 float ky=dy==0?1.0:(abs(dy)==1?0.6666667:0.1666667);
 float w=kx*ky*exp(-depth/settings.x)*pow(nd,settings.y)*exp(-delta/sigma)*v.w;
 sum+=v.xyz*w;total+=w;
 }
 outputs[i]=vec4(sum/total,center.w);
)S";
inline std::string hybridAtrousGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct History{vec4 value,normalDepth,moments;uvec4 identity;};
layout(std430,binding=0) readonly buffer A{History guides[];};
layout(std430,binding=1) readonly buffer B{vec4 values[];};
layout(std430,binding=2) writeonly buffer C{vec4 outputs[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAtrousBody+"}";
}
inline std::string hybridAtrousMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
struct History{float4 value,normalDepth,moments;uint4 identity;};
struct Params{uint4 counts;float4 settings;};
kernel void atrous(const device History* guides [[buffer(0)]],const device float4* values [[buffer(1)]],device float4* outputs [[buffer(2)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S")+hybridAtrousBody+"}";
}
inline gfx::ComputeHandle createHybridAtrous(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridAtrousMetal(),g=hybridAtrousGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid variance atrous";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridAtrous(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer guides,HybridLightingBuffer values,HybridLightingBuffer output,const HybridAtrousParams& u,uint64_t budget){
 uint64_t n=uint64_t(u.counts[0])*u.counts[1];uint32_t step=u.counts[2];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>UINT32_MAX||n>budget/25||u.counts[0]>2147483000u||u.counts[1]>2147483000u||!step||step>64||(step&(step-1))||
 !(u.settings[0]>0&&u.settings[0]<=1&&u.settings[1]>0&&u.settings[1]<=256&&u.settings[2]>0&&u.settings[2]<=64&&u.settings[3]>0&&u.settings[3]<=1e10f))return false;
 HybridLightingBuffer b[]={guides,values,output};uint64_t sizes[]={n*64,n*16,n*16};
 for(unsigned i=0;i<3;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
// Fixed temporal moments guide all iterations. Host extracts history values
// into separate buffer, ping-pongs values with steps 1,2,4,... and orders
// passes. Nonnegative RGB/scalar only; invalid center remains unchanged.
}
