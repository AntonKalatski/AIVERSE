#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfHeightDispatch.h"
namespace aiverse::render::hybrid {
// Mesh input is unsigned nearest distance, terrain input is interval.
// Missing coverage in either source is unknown, never empty.
struct alignas(16) SdfComposeParams {uint32_t counts[4];float settings[4];};
static_assert(sizeof(SdfComposeParams)==32);
inline constexpr char sdfComposeBody[]=R"S(
 if(i>=counts.x)return;
 outputValues[i]=vec2(-1.0,-1.0);
 vec2 t=terrain[i];float m=mesh[i];
 if(!(t.x>=0.0&&t.y>=t.x&&t.y<3.402823e38&&m>=0.0&&m<3.402823e38))return;
 float lo=min(t.x,max(0.0,m-settings.x));
 float hi=min(t.y,m+settings.x);
 outputValues[i]=vec2(min(lo,settings.y),min(hi,settings.y));
)S";
inline std::string sdfComposeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Terrain{vec2 terrain[];};
layout(std430,binding=1) readonly buffer Mesh{float mesh[];};
layout(std430,binding=2) writeonly buffer Output{vec2 outputValues[];};
layout(std140,binding=8) uniform Params{uvec4 counts;vec4 settings;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+sdfComposeBody+"}";
}
inline std::string sdfComposeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
struct Params{uint4 counts;float4 settings;};
kernel void composeSdf(const device float2* terrain [[buffer(0)]],const device float* mesh [[buffer(1)]],device float2* outputValues [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=u.counts;float4 settings=u.settings;
)S"))+sdfComposeBody+"}";
}
inline gfx::ComputeHandle createSdfComposePipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=sdfComposeMetal(),g=sdfComposeGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="SDF terrain mesh composition";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;
 return dev.createCompute(d);
}
inline bool dispatchSdfCompose(gfx::Device& dev,gfx::ComputeHandle p,
 gfx::BufferHandle terrain,uint64_t terrainBytes,gfx::BufferHandle mesh,uint64_t meshBytes,
 gfx::BufferHandle output,uint64_t outputBytes,const SdfComposeParams& u){
 uint64_t n=u.counts[0];
 if(!p.valid()||!dev.supportsCompute()||!dev.gpuHealthy()||!terrain.valid()||!mesh.valid()||!output.valid()||
 terrain.id==mesh.id||terrain.id==output.id||mesh.id==output.id||!n||n>42875||
 n>terrainBytes/8||n>meshBytes/4||n>outputBytes/8||
 !std::isfinite(u.settings[0])||u.settings[0]<0||!std::isfinite(u.settings[1])||u.settings[1]<=0)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,terrain);dev.setComputeBuffer(1,mesh);dev.setComputeBuffer(2,output);
 dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(uint32_t(n));
}
}
