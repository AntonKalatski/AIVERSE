#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiShadowTrace.h"
namespace aiverse::render::hybrid {
inline std::string ddgiShadowResolveSource(bool metal,bool scatter){
 std::string s=metal?"#include <metal_stdlib>\nusing namespace metal;\n":"#version 450\nlayout(local_size_x=64) in;\n";
 s+=metal?"struct Candidate {float4 origin,direction,irradiance;}; struct Hit {float4 trace,normal;uint4 source;};\n":"struct Candidate {vec4 origin,direction,irradiance;}; struct Hit {vec4 trace,normal;uvec4 source;};\n";
 if(!scatter)return s+(metal?AIVERSE_MSL_SOURCE(R"S(
kernel void shadowInit(device const Candidate* candidates [[buffer(0)]],device float* visibility [[buffer(1)]],constant uint4& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=u.x)return;
)S"):R"S(
layout(std430,binding=12) readonly buffer C {Candidate candidates[];};
layout(std430,binding=13) writeonly buffer V {float visibility[];};
layout(std140,binding=16) uniform U {uvec4 u;};
void main(){uint i=gl_GlobalInvocationID.x;if(i>=u.x)return;
)S")+R"S(
 Candidate c=candidates[i];
 visibility[i]=(c.origin.w<=0.0||c.irradiance.w<=0.0||dot(c.irradiance.xyz,c.irradiance.xyz)<=0.0)?1.0:-1.0;
}
)S";
 return s+ddgiShadowVisibilitySource(metal)+(metal?AIVERSE_MSL_SOURCE(R"S(
struct U {uint4 counts;float4 params;};
kernel void shadowScatter(device const Candidate* candidates [[buffer(0)]],device const Hit* hits [[buffer(1)]],
 device const uint* counter [[buffer(2)]],device float* visibility [[buffer(3)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 if(i>=min(counter[0],u.counts.y))return;
)S"):R"S(
layout(std430,binding=12) readonly buffer C {Candidate candidates[];};
layout(std430,binding=13) readonly buffer H {Hit hits[];};
layout(std430,binding=14) readonly buffer N {uint counter;};
layout(std430,binding=15) buffer V {float visibility[];};
layout(std140,binding=16) uniform U {uvec4 counts;vec4 params;} u;
void main(){uint i=gl_GlobalInvocationID.x;if(i>=min(counter,u.counts.y))return;
)S")+R"S(
 Hit h=hits[i];uint j=h.source.x;if(j>=u.counts.x)return;
 Candidate c=candidates[j];
 if(c.origin.w<=0.0||c.irradiance.w<=0.0)return;
 visibility[j]=ddgiShadowVisibility(h.trace,c.direction.w,u.params.x);
}
)S";
}
inline gfx::ComputeHandle createDdgiShadowResolvePipeline(gfx::Device& d,bool scatter){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiShadowResolveSource(true,scatter),g=ddgiShadowResolveSource(false,scatter);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI shadow resolve";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
inline bool dispatchDdgiShadowResolve(gfx::Device& d,gfx::ComputeHandle init,gfx::ComputeHandle scatter,
 gfx::BufferHandle candidates,gfx::BufferHandle hits,gfx::BufferHandle counter,gfx::BufferHandle visibility,
 uint32_t count,uint32_t capacity,uint32_t queueCapacity,uint32_t hitCapacity,float traceLimit){
 if(!init.valid()||!scatter.valid()||!count||count>capacity||!queueCapacity||queueCapacity>hitCapacity||
 !std::isfinite(traceLimit)||traceLimit<=0||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={candidates,hits,counter,visibility};
 for(int i=0;i<4;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(init))return false;
 d.setComputeBuffer(0,candidates);d.setComputeBuffer(1,visibility);
 uint32_t n[4]={count,0,0,0};d.setComputeUniforms(n,sizeof n);
 bool ok=d.dispatchChecked(count,1);d.endCompute();if(!ok)return false;
 if(!d.beginCompute(scatter))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<4;++i)d.setComputeBuffer(i,h[i]);
 struct alignas(16) U{uint32_t counts[4];float params[4];} u{{count,queueCapacity,0,0},{traceLimit,0,0,0}};
 d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(queueCapacity,1);
}
}
