#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiLightCandidates.h"
#include "LumaWeaveDdgiLightGridLookup.h"
namespace aiverse::render::hybrid {
// Each surfel gets a fixed-width tile of its local+global list.
// Invalid cell coordinates fall back to the full light list.
inline std::string ddgiIndexedCandidatesSource(bool metal){
 auto lookup=ddgiLightGridLookupSource(metal);
 if(!metal){
  auto at=lookup.find("#define CELL_ARG");
  if(at==std::string::npos)return {};
  lookup.insert(at,"layout(std430,binding=3) readonly buffer Cells {DdgiLightCell ddgiLightCells[];};\n");
 }
 return std::string(metal?"#include <metal_stdlib>\nusing namespace metal;\n":"#version 450\nlayout(local_size_x=64) in;\n")+ddgiGpuLightCandidateSource(metal)+lookup+(metal?AIVERSE_MSL_SOURCE(R"S(
struct Surface {float4 positionRadius,normal,albedo,direct,emissive;};
struct U {uint4 tile,counts;float4 params;};
kernel void indexedCandidates(device const Surface* surfaces [[buffer(0)]],device const DdgiLight* lights [[buffer(1)]],
 device DdgiLightCandidate* output [[buffer(2)]],device const DdgiLightCell* cells [[buffer(3)]],
 device const uint* indices [[buffer(4)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define FIND(p) ddgiFindLightCell(cells,p,u.params.x,u.counts.y)
#define CELL(i) cells[i]
#define ZERO float4(0.0)
)S"):R"S(
struct Surface {vec4 positionRadius,normal,albedo,direct,emissive;};
layout(std430,binding=0) readonly buffer S {Surface surfaces[];};
layout(std430,binding=1) readonly buffer L {DdgiLight lights[];};
layout(std430,binding=2) writeonly buffer O {DdgiLightCandidate outputCandidates[];};
layout(std430,binding=4) readonly buffer I {uint indices[];};
layout(std140,binding=8) uniform U {uvec4 tile,counts;vec4 params;} u;
#define FIND(p) ddgiFindLightCell(p,u.params.x,u.counts.y)
#define CELL(i) ddgiLightCells[i]
#define ZERO vec4(0.0)
#define output outputCandidates
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.tile.y*u.tile.w)return;
 Surface s=surfaces[u.tile.x+i/u.tile.w];
 uint j=u.tile.z+i%u.tile.w;
 DdgiLightCandidate c;c.origin=ZERO;c.direction=ZERO;c.irradiance=ZERO;
 int cell=FIND(s.positionRadius.xyz);uint light=0xffffffffu;
 if(cell==-2){if(j<u.counts.x)light=j;}
 else if(j<u.counts.z){if(j<u.counts.w)light=indices[j];}
 else if(cell>=0){
  DdgiLightCell e=CELL(cell);uint k=j-u.counts.z;
  if(k<e.count&&e.first<u.counts.w&&k<u.counts.w-e.first)light=indices[e.first+k];
 }
 if(light<u.counts.x)c=ddgiLightCandidate(s.positionRadius.xyz,s.normal.xyz,lights[light],u.params.y);
 output[i]=c;
}
)S";
}
struct alignas(16) DdgiIndexedCandidateUniforms {
 uint32_t tile[4]{},counts[4]{};float params[4]{};
};
inline gfx::ComputeHandle createDdgiIndexedCandidatesPipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiIndexedCandidatesSource(true),g=ddgiIndexedCandidatesSource(false);if(g.empty())return {};
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI indexed candidates";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;return d.createCompute(desc);
}
inline bool dispatchDdgiIndexedCandidates(gfx::Device& d,gfx::ComputeHandle pipeline,
 gfx::BufferHandle surfaces,gfx::BufferHandle lights,gfx::BufferHandle output,gfx::BufferHandle cells,gfx::BufferHandle indices,
 const DdgiIndexedCandidateUniforms& u,uint32_t surfaceCapacity,uint32_t lightCapacity,uint32_t cellCapacity,
 uint32_t indexCapacity,uint32_t pairCapacity,uint64_t maxPairs){
 uint64_t pairs=uint64_t(u.tile[1])*u.tile[3];
 if(!pipeline.valid()||!pairs||pairs>pairCapacity||pairs>maxPairs||uint64_t(u.tile[0])+u.tile[1]>surfaceCapacity||
 uint64_t(u.tile[2])+u.tile[3]>UINT32_MAX||u.counts[0]>lightCapacity||u.counts[1]>cellCapacity||
 u.counts[3]>indexCapacity||u.counts[2]>u.counts[3]||!std::isfinite(u.params[0])||u.params[0]<=0||
 !std::isfinite(u.params[1])||u.params[1]<=0||!d.gpuHealthy())return false;
 gfx::BufferHandle h[]={surfaces,lights,output,cells,indices};
 for(int i=0;i<5;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<5;++i)d.setComputeBuffer(i,h[i]);
 d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(uint32_t(pairs),1);
}
}
