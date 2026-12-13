#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoResolve.h"
#include "LumaWeaveHybridAoComputeBackend.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAoReceiver {float positionRadius[4],normalBias[4],settings[4];};
static_assert(sizeof(HybridAoReceiver)==48);
inline constexpr char hybridAoRayBody[]=R"S(
 if(i>=counts.x)return;
 uint receiver=i/counts.y,j=i%counts.y;
 Receiver s=receivers[receiver];Ray r;r.originMax=vec4(0.0);r.directionEpsilon=vec4(0.0);
 float nl=length(s.normalBias.xyz);
 bool valid=nl>0.0&&nl<3.402823e38&&s.positionRadius.w>0.0&&s.positionRadius.w<=1e6&&s.normalBias.w>=0.0&&s.normalBias.w<s.positionRadius.w&&s.settings.x>0.0&&s.settings.x<s.positionRadius.w;
 for(uint k=0u;k<3u;++k)if(!(abs(s.positionRadius[k])<=1e6))valid=false;
 if(valid){
 vec3 n=s.normalBias.xyz/nl;
 vec3 axis=abs(n.z)<0.999?vec3(0.0,0.0,1.0):vec3(1.0,0.0,0.0);
 vec3 t=normalize(cross(axis,n)),b=cross(n,t);
 uint seed=receiver^(counts.z*0x9e3779b9u);seed^=seed>>16;seed*=0x7feb352du;seed^=seed>>15;seed*=0x846ca68bu;seed^=seed>>16;
 float phase=float(seed>>8u)/16777216.0;
 float u=(float(j)+0.5)/float(counts.y),phi=6.28318530718*(phase+float(j)*0.61803398875);
 float a=sqrt(u);
 vec3 d=t*(a*cos(phi))+b*(a*sin(phi))+n*sqrt(1.0-u);
 r.originMax=vec4(s.positionRadius.xyz+n*s.normalBias.w,s.positionRadius.w);
 r.directionEpsilon=vec4(d,s.settings.x);
 }
 rays[i]=r;
 if(j==0u)ranges[receiver]=uvec4(i,counts.y,0u,0u);
)S";
inline std::string hybridAoRaysGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Receiver{vec4 positionRadius,normalBias,settings;};
struct Ray{vec4 originMax,directionEpsilon;};
layout(std430,binding=0) readonly buffer A{Receiver receivers[];};
layout(std430,binding=1) writeonly buffer B{Ray rays[];};
layout(std430,binding=2) writeonly buffer C{uvec4 ranges[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoRayBody+"}";
}
inline std::string hybridAoRaysMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Receiver{float4 positionRadius,normalBias,settings;};
struct Ray{float4 originMax,directionEpsilon;};
kernel void cs_main(const device Receiver* receivers [[buffer(0)]],device Ray* rays [[buffer(1)]],device uint4* ranges [[buffer(2)]],constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"))+hybridAoRayBody+"}";
}
inline gfx::ComputeHandle createHybridAoRays(gfx::Device& dev){
 if(!hybridAoComputeBackend(dev,3))return {};
 auto m=hybridAoRaysMetal(),g=hybridAoRaysGLSL();gfx::ComputeDesc d{};d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid AO rays";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;return createHybridAoPortableCompute(dev,d,7u);
}
inline bool dispatchHybridAoRays(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer receivers,HybridLightingBuffer rays,HybridLightingBuffer ranges,uint32_t count,uint32_t perReceiver,uint32_t frame,uint64_t budget){
 uint64_t n=uint64_t(count)*perReceiver;
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||!perReceiver||perReceiver>1024||n>UINT32_MAX||n>budget)return false;
 HybridLightingBuffer b[]={receivers,rays,ranges};uint64_t sizes[]={uint64_t(count)*48,n*32,uint64_t(count)*16};
 for(unsigned i=0;i<3;++i){if(!b[i].handle.valid()||b[i].bytes<sizes[i])return false;for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;}
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<3;++i)dev.setComputeBuffer(i,b[i].handle);
 uint32_t u[]={uint32_t(n),perReceiver,frame,0u};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
// Invalid receivers emit invalid rays; downstream must preserve unknown.
// Equal-weight cosine hemisphere samples, frame-rotated azimuth.
}
