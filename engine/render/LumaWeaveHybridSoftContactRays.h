#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoWeighted.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridSoftContactReceiver {
 float positionRange[4],normalBias[4],light[4],settings[4];
 uint32_t mode[4]; // 0 directional toward light, 1 local position
};
static_assert(sizeof(HybridSoftContactReceiver)==80);
inline constexpr char hybridSoftContactBody[]=R"S(
 if(i>=count)return;
 uint receiver=i/perReceiver,j=i%perReceiver;
 Receiver s=receivers[receiver];Ray r;r.originMax=vec4(0.0);r.directionEpsilon=vec4(0.0);
 float nl=length(s.normalBias.xyz);
 bool valid=s.mode.x<=1u&&nl>0.0&&nl<3.402823e38&&s.positionRange.w>0.0&&s.positionRange.w<=1e6&&s.normalBias.w>=0.0&&s.normalBias.w<s.positionRange.w&&s.settings.x>0.0&&s.settings.x<s.positionRange.w;
 for(uint k=0u;k<3u;++k)if(!(abs(s.positionRange[k])<=1e6&&abs(s.light[k])<=1e6))valid=false;
 if(valid){
 vec3 n=s.normalBias.xyz/nl,o=s.positionRange.xyz+n*s.normalBias.w;
 vec3 d=s.mode.x==0u?s.light.xyz:s.light.xyz-o;
 float len=length(d);
 if(len>0.0&&len<3.402823e38){
 d/=len;float limit=s.mode.x==0u?s.positionRange.w:min(s.positionRange.w,len-s.settings.x);
 float radius=s.light.w;
 if(radius>=0.0&&radius<=1e5&&(s.mode.x!=0u||radius<=1.0)){
 vec3 axis=abs(d.z)<0.999?vec3(0.0,0.0,1.0):vec3(1.0,0.0,0.0);
 vec3 t=normalize(cross(axis,d)),b=cross(d,t);
 uint seed=receiver^(frame*0x9e3779b9u);seed^=seed>>16;seed*=0x7feb352du;seed^=seed>>15;
 float phi=6.28318530718*(float(seed>>8u)/16777216.0+float(j)*0.61803398875);
 float rho=sqrt((float(j)+0.5)/float(perReceiver))*radius;
 vec3 offset=(t*cos(phi)+b*sin(phi))*rho;
 if(s.mode.x==0u)d=normalize(d+offset);
 else{vec3 target=s.light.xyz+offset-o;float l=length(target);d=target/max(l,1e-20);limit=min(s.positionRange.w,l-s.settings.x);}
 if(dot(n,d)>0.0&&limit>s.settings.x){
 r.originMax=vec4(o,limit);r.directionEpsilon=vec4(d,s.settings.x);
 }
 }
 }
 }
 rays[i]=r;
)S";
inline std::string hybridSoftContactGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Receiver{vec4 positionRange,normalBias,light,settings;uvec4 mode;};
struct Ray{vec4 originMax,directionEpsilon;};
layout(std430,binding=0) readonly buffer A{Receiver receivers[];};
layout(std430,binding=1) writeonly buffer B{Ray rays[];};
layout(std140,binding=8) uniform Params{uint count;uint perReceiver,frame,p2;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridSoftContactBody+"}";
}
inline std::string hybridSoftContactMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
struct Receiver{float4 positionRange,normalBias,light,settings;uint4 mode;};
struct Ray{float4 originMax,directionEpsilon;};
kernel void contactRays(const device Receiver* receivers [[buffer(0)]],device Ray* rays [[buffer(1)]],constant uint4& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.x,perReceiver=p.y,frame=p.z;
)S")+hybridSoftContactBody+"}";
}
inline gfx::ComputeHandle createHybridSoftContactRays(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridSoftContactMetal(),g=hybridSoftContactGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid soft contact rays";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return dev.createCompute(d);
}
inline bool dispatchHybridSoftContactRays(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer receivers,HybridLightingBuffer rays,uint32_t receiversCount,uint32_t perReceiver,uint32_t frame,uint64_t budget){
 uint64_t total=uint64_t(receiversCount)*perReceiver;if(!perReceiver||perReceiver>256||total>UINT32_MAX)return false;uint32_t count=uint32_t(total);
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>budget||!receivers.handle.valid()||!rays.handle.valid()||receivers.handle.id==rays.handle.id||receiversCount>receivers.bytes/80||count>rays.bytes/32)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,receivers.handle);dev.setComputeBuffer(1,rays.handle);uint32_t u[4]={count,perReceiver,frame,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Local lights include spots after host cone/range culling. Invalid rays
// are unknown, not visible. Host supplies regional coordinates and bias.
}
