#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridLightingDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridTemporalPixel {
 float value[4],normalDepth[4],motion[4];
 uint32_t identity[4];
};
struct alignas(16) HybridTemporalHistory {
 float value[4],normalDepth[4],moments[4];
 uint32_t identity[4];
};
struct alignas(16) HybridTemporalParams {uint32_t counts[4];float settings[4];};
static_assert(sizeof(HybridTemporalPixel)==64);
static_assert(sizeof(HybridTemporalHistory)==64);
inline constexpr char hybridTemporalBody[]=R"S(
 if(i>=counts.x*counts.y)return;
 Pixel c=current[i];History o;
 o.value=vec4(0.0);o.normalDepth=c.normalDepth;o.identity=c.identity;o.moments=vec4(0.0);
 float nl=length(c.normalDepth.xyz);
 bool valid=c.value.w>0.0&&c.value.w<=1.0&&nl>0.0&&nl<3.402823e38&&c.normalDepth.w>0.0&&c.normalDepth.w<=1e20;
 for(uint k=0u;k<3u;++k)if(!(c.value[k]>=0.0&&c.value[k]<=1e10))valid=false;
 if(!valid){outputHistory[i]=o;return;}
 float lum=dot(c.value.xyz,vec3(0.2126,0.7152,0.0722));
 o.value=c.value;o.moments=vec4(lum,lum*lum,1.0,0.0);
 vec2 p=vec2(float(i%counts.x),float(i/counts.x))+c.motion.xy;
 if(counts.z==1u&&c.motion.w==1.0&&c.motion.z>0.0&&c.motion.z<=1e20&&p.x>=0.0&&p.y>=0.0&&p.x<float(counts.x)&&p.y<float(counts.y)){
 uint j=uint(p.y)*counts.x+uint(p.x);History h=previous[j];
 float hl=length(h.normalDepth.xyz);
 bool match=true;for(uint k=0u;k<4u;++k)if(h.identity[k]!=c.identity[k])match=false;
 if(match&&h.value.w>0.0&&h.value.w<=1.0&&hl>0.0&&hl<3.402823e38&&
 abs(h.normalDepth.w-c.motion.z)<=settings.x*max(c.motion.z,1e-4)&&dot(h.normalDepth.xyz/hl,c.normalDepth.xyz/nl)>=settings.y&&h.moments.z>=1.0&&h.moments.z<=settings.w){
 bool hv=true;for(uint k=0u;k<3u;++k)if(!(h.value[k]>=0.0&&h.value[k]<=1e10))hv=false;
 if(hv&&h.moments.x>=0.0&&h.moments.x<=1e10&&h.moments.y>=0.0&&h.moments.y<=1e20){
 float w=min(settings.z,h.moments.z/(h.moments.z+1.0))*h.value.w;
 vec3 low=c.value.xyz,high=c.value.xyz;
 for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
 int x=int(i%counts.x)+dx,y=int(i/counts.x)+dy;
 if(x<0||y<0||x>=int(counts.x)||y>=int(counts.y))continue;
 Pixel q=current[uint(y)*counts.x+uint(x)];
 bool same=true;for(uint k=0u;k<4u;++k)if(q.identity[k]!=c.identity[k])same=false;
 float ql=length(q.normalDepth.xyz);
 if(!same||!(q.value.w>0.0&&q.value.w<=1.0&&ql>0.0&&ql<3.402823e38&&
 abs(q.normalDepth.w-c.normalDepth.w)<=settings.x*max(c.normalDepth.w,1e-4)&&
 dot(q.normalDepth.xyz/ql,c.normalDepth.xyz/nl)>=settings.y))continue;
 bool good=true;for(uint k=0u;k<3u;++k)if(!(q.value[k]>=0.0&&q.value[k]<=1e10))good=false;
 if(good){low=min(low,q.value.xyz);high=max(high,q.value.xyz);}
 }
 vec3 clipped=clamp(h.value.xyz,low,high);
 o.value.xyz=mix(c.value.xyz,clipped,w);
 float cl=dot(clipped,vec3(0.2126,0.7152,0.0722));
 if((clipped.x!=h.value.x||clipped.y!=h.value.y||clipped.z!=h.value.z))o.moments.xy=mix(o.moments.xy,vec2(cl,cl*cl),w);
 else o.moments.xy=mix(o.moments.xy,h.moments.xy,w);
 o.moments.z=min(h.moments.z+1.0,settings.w);
 }
 }
 }
 outputHistory[i]=o;
)S";
inline std::string hybridTemporalGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Pixel{vec4 value,normalDepth,motion;uvec4 identity;};
struct History{vec4 value,normalDepth,moments;uvec4 identity;};
layout(std430,binding=0) readonly buffer A{Pixel current[];};
layout(std430,binding=1) readonly buffer B{History previous[];};
layout(std430,binding=2) writeonly buffer C{History outputHistory[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridTemporalBody+"}";
}
inline std::string hybridTemporalMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
struct Pixel{float4 value,normalDepth,motion;uint4 identity;};
struct History{float4 value,normalDepth,moments;uint4 identity;};
struct Params{uint4 counts;float4 settings;};
kernel void temporal(const device Pixel* current [[buffer(0)]],const device History* previous [[buffer(1)]],device History* outputHistory [[buffer(2)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts;float4 settings=p.settings;
)S")+hybridTemporalBody+"}";
}
inline gfx::ComputeHandle createHybridTemporal(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridTemporalMetal(),g=hybridTemporalGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid temporal";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridTemporal(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer current,HybridLightingBuffer previous,HybridLightingBuffer output,const HybridTemporalParams& u,uint64_t budget){
 uint64_t n=uint64_t(u.counts[0])*u.counts[1];
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!n||n>UINT32_MAX||n>budget/9||u.counts[0]>2147483646u||u.counts[1]>2147483646u||u.counts[2]>1||!(u.settings[0]>=0&&u.settings[0]<=1&&u.settings[1]>=0&&u.settings[1]<=1&&u.settings[2]>=0&&u.settings[2]<1&&u.settings[3]>=1&&u.settings[3]<=1024))return false;
 HybridLightingBuffer b[]={current,previous,output};
 for(unsigned i=0;i<3;++i){if(!b[i].handle.valid()||n>b[i].bytes/64)return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,b[i].handle);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
// Motion.xy maps current pixel index to previous pixel coordinates;
// motion.z is expected previous linear depth, motion.w validity.
// Host certifies same camera/world/effect/exposure and resets on cuts.
// Nonnegative scalar/RGB effects only; signed bent normals need separate path.
}
