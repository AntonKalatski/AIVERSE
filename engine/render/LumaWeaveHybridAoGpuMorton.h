#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoGpuBuild.h"
#include "../spatial/MortonKeyMergeShader.h"

namespace aiverse::render::hybrid {
// Spatially ordered balanced BVH, using 10 Morton bits per axis. This is
// not a radix-tree/Karras LBVH: preserve the existing 48-byte node ABI and
// complete heap, but group nearby triangle centroids into adjacent leaves.
// Merge sort is parallel, deterministic and works for non-power-of-two N.
struct HybridAoGpuMortonPlan {
 uint64_t bytes{},buildWork{},refitWork{};
 uint32_t mergeRounds{};
 bool valid()const{return bytes!=0;}
};
inline HybridAoGpuMortonPlan hybridAoGpuMortonPlan(const HybridAoGpuTreeLayout& tree){
 if(!tree.valid()||tree.triangles>4000000||
    tree.nodes!=2*tree.leaves-1||tree.bytes!=uint64_t(tree.triangles+uint64_t(tree.nodes))*48)return {};
 const uint64_t n=tree.triangles;
 uint32_t rounds=0;uint64_t mergeWork=0;
 // Each thread binary-searches the opposite run and writes one unique rank.
 // Charge upper bounds on comparisons, reads and writes per logical item;
 // units are admission estimates, not measured GPU cycles.
 for(uint32_t width=1;width<tree.triangles;width*=2){
  ++rounds;mergeWork+=n*(uint64_t(rounds)+4);
 }
 // Final geometry + raw gathered triangles + two uint2 key/id arrays.
 // Refit: gather + scatter + leaf scans + internal union. Rebuild additionally
 // generates a provisional root, keys and sorted permutation.
 const uint64_t refit=tree.work+n;
 return {tree.bytes+n*64,refit+n+tree.triangles+tree.nodes+mergeWork,refit,rounds};
}
struct alignas(16) HybridAoGpuMortonParams {
 uint32_t counts[4]; // N, merge width, reserved, reserved
 uint32_t offsets[4]; // absolute element bases of bindings 0,1,2
};
static_assert(sizeof(HybridAoGpuMortonParams)==32);

inline constexpr auto& hybridAoGpuMortonMath=aiverse::spatial::kMortonKeyMergeShader;
inline constexpr char hybridAoGpuMortonKeyBody[]=R"S(
 if(i>=counts.x)return;
 Triangle t=rawTriangles[offsets.x+i];Node root=nodes[offsets.y];
 uint key=0xffffffffu;
 if(t.a.w==1.0&&t.b.w==1.0&&(t.c.w==1.0||
    (t.c.w<=-1.0&&t.c.w>=-4000000.0&&floor(t.c.w)==t.c.w))&&
    root.lo.x<=root.hi.x&&root.lo.y<=root.hi.y&&root.lo.z<=root.hi.z){
  vec3 center=(t.a.xyz+t.b.xyz+t.c.xyz)*(1.0/3.0);
  vec3 extent=max(root.hi.xyz-root.lo.xyz,vec3(1e-12));
  vec3 p=clamp((center-root.lo.xyz)/extent,vec3(0.0),vec3(1.0));
  uvec3 q=uvec3(p*1023.0);
  key=spreadMorton(q.x)|(spreadMorton(q.y)<<1u)|(spreadMorton(q.z)<<2u);
 }
 // Original ordinal is the unique secondary key, including invalid input.
 outputKeys[offsets.z+i]=uvec2(key,i);
)S";
inline constexpr char hybridAoGpuMortonMergeBody[]=R"S(
 if(i>=counts.x)return;
 uint width=counts.y;
 if(width==0u)return;
 SPATIUM_MORTON_MERGE(i,counts.x,width,inputKeys,outputKeys,offsets.x,offsets.y)
)S";
inline constexpr char hybridAoGpuMortonScatterBody[]=R"S(
 if(i>=counts.x)return;
 uint j=inputKeys[offsets.y+i].y;
 Triangle t;t.a=vec4(0.0);t.b=vec4(0.0);t.c=vec4(0.0);
 if(j<counts.x)t=rawTriangles[offsets.x+j];
 triangles[offsets.z+i]=t;
)S";
// Regional builds retain only the original ordinal (uint32) after sorting.
// Flat builds keep their original key-pair path and ABI.
inline constexpr char hybridAoGpuMortonCompactBody[]=R"S(
 if(i>=counts.x)return;
 permutation[offsets.y+i]=inputKeys[offsets.x+i].y;
)S";
inline constexpr char hybridAoGpuMortonOrdinalScatterBody[]=R"S(
 if(i>=counts.x)return;
 uint j=permutation[offsets.y+i];
 Triangle t;t.a=vec4(0.0);t.b=vec4(0.0);t.c=vec4(0.0);
 if(j<counts.x)t=rawTriangles[offsets.x+j];
 triangles[offsets.z+i]=t;
)S";
enum class HybridAoGpuMortonPass : uint32_t { Keys,Merge,Scatter,Compact,OrdinalScatter };
inline constexpr const char* hybridAoGpuMortonBody(HybridAoGpuMortonPass p){
 switch(p){
 case HybridAoGpuMortonPass::Keys:return hybridAoGpuMortonKeyBody;
 case HybridAoGpuMortonPass::Merge:return hybridAoGpuMortonMergeBody;
 case HybridAoGpuMortonPass::Scatter:return hybridAoGpuMortonScatterBody;
 case HybridAoGpuMortonPass::Compact:return hybridAoGpuMortonCompactBody;
 case HybridAoGpuMortonPass::OrdinalScatter:return hybridAoGpuMortonOrdinalScatterBody;
 }
 return "";
}
inline std::string hybridAoGpuMortonGlsl(HybridAoGpuMortonPass pass){
 std::string s=R"S(#version 450
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};struct Node{vec4 lo,hi;uvec4 links;};
layout(std140,binding=8) uniform Params{uvec4 counts,offsets;};
)S";
 if(pass==HybridAoGpuMortonPass::Keys)s+=R"S(
layout(std430,binding=0) readonly buffer Raw{Triangle rawTriangles[];};
layout(std430,binding=1) readonly buffer Nodes{Node nodes[];};
layout(std430,binding=2) writeonly buffer Keys{uvec2 outputKeys[];};
)S";
 else if(pass==HybridAoGpuMortonPass::Merge)s+=R"S(
layout(std430,binding=0) readonly buffer InKeys{uvec2 inputKeys[];};
layout(std430,binding=1) writeonly buffer OutKeys{uvec2 outputKeys[];};
)S";
 else if(pass==HybridAoGpuMortonPass::Compact)s+=R"S(
layout(std430,binding=0) readonly buffer Keys{uvec2 inputKeys[];};
layout(std430,binding=1) writeonly buffer Permutation{uint permutation[];};
)S";
 else if(pass==HybridAoGpuMortonPass::OrdinalScatter)s+=R"S(
layout(std430,binding=0) readonly buffer Raw{Triangle rawTriangles[];};
layout(std430,binding=1) readonly buffer Permutation{uint permutation[];};
layout(std430,binding=2) writeonly buffer Output{Triangle triangles[];};
)S";
 else s+=R"S(
layout(std430,binding=0) readonly buffer Raw{Triangle rawTriangles[];};
layout(std430,binding=1) readonly buffer Keys{uvec2 inputKeys[];};
layout(std430,binding=2) writeonly buffer Output{Triangle triangles[];};
)S";
 s+=hybridAoGpuMortonMath;s+="\nvoid main(){uint i=gl_GlobalInvocationID.x;\n";
 s+=hybridAoGpuMortonBody(pass);
 return s+"}";
}
inline std::string hybridAoGpuMortonMsl(HybridAoGpuMortonPass pass){
 std::string s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
struct Triangle{float4 a,b,c;};struct Node{float4 lo,hi;uint4 links;};
struct Params{uint4 counts,offsets;};
)S");
 s+=hybridAoGpuMortonMath;
 if(pass==HybridAoGpuMortonPass::Keys)s+=AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device Triangle* rawTriangles [[buffer(0)]],
 const device Node* nodes [[buffer(1)]],device uint2* outputKeys [[buffer(2)]],
 constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts,offsets=p.offsets;
)S");
 else if(pass==HybridAoGpuMortonPass::Merge)s+=AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device uint2* inputKeys [[buffer(0)]],
 device uint2* outputKeys [[buffer(1)]],constant Params& p [[buffer(8)]],
 uint i [[thread_position_in_grid]]){uint4 counts=p.counts,offsets=p.offsets;
)S");
 else if(pass==HybridAoGpuMortonPass::Compact)s+=AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device uint2* inputKeys [[buffer(0)]],
 device uint* permutation [[buffer(1)]],constant Params& p [[buffer(8)]],
 uint i [[thread_position_in_grid]]){uint4 counts=p.counts,offsets=p.offsets;
)S");
 else if(pass==HybridAoGpuMortonPass::OrdinalScatter)s+=AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device Triangle* rawTriangles [[buffer(0)]],
 const device uint* permutation [[buffer(1)]],device Triangle* triangles [[buffer(2)]],
 constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts,offsets=p.offsets;
)S");
 else s+=AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(const device Triangle* rawTriangles [[buffer(0)]],
 const device uint2* inputKeys [[buffer(1)]],device Triangle* triangles [[buffer(2)]],
 constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=p.counts,offsets=p.offsets;
)S");
 s+=hybridAoGpuMortonBody(pass);
 return s+"}";
}
inline gfx::ComputeHandle createHybridAoGpuMorton(gfx::Device& d,HybridAoGpuMortonPass pass){
 const auto g=hybridAoGpuMortonGlsl(pass),m=hybridAoGpuMortonMsl(pass);
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();
 desc.label=pass==HybridAoGpuMortonPass::Keys?"AO Morton keys":
  pass==HybridAoGpuMortonPass::Merge?"AO Morton merge":
  pass==HybridAoGpuMortonPass::Compact?"AO Morton compact permutation":
  pass==HybridAoGpuMortonPass::OrdinalScatter?"AO Morton ordinal scatter":"AO Morton scatter";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,(pass==HybridAoGpuMortonPass::Merge||pass==HybridAoGpuMortonPass::Compact)?3u:7u);
}
inline bool encodeHybridAoGpuMorton(gfx::Device& d,gfx::ComputeHandle pipeline,
 HybridAoGpuMortonPass pass,HybridLightingBuffer a,HybridLightingBuffer b,
 HybridLightingBuffer c,uint32_t count,uint32_t width=0,
 uint32_t aBase=0,uint32_t bBase=0,uint32_t cBase=0){
 if(uint32_t(pass)>uint32_t(HybridAoGpuMortonPass::OrdinalScatter)||!count||count>4000000||!pipeline.valid()||!d.gpuHealthy()||!d.supportsCompute())return false;
 if(pass==HybridAoGpuMortonPass::Merge&&(!width||width>=count||(width&(width-1))))return false;
 const uint64_t n=count;
 uint64_t elements[3]{n,1,n},strides[3]{48,48,8};unsigned bindings=3;
 if(pass==HybridAoGpuMortonPass::Merge){elements[1]=n;strides[0]=strides[1]=8;bindings=2;}
 if(pass==HybridAoGpuMortonPass::Scatter||pass==HybridAoGpuMortonPass::OrdinalScatter){elements[1]=n;strides[1]=pass==HybridAoGpuMortonPass::Scatter?8:4;strides[2]=48;}
 if(pass==HybridAoGpuMortonPass::Compact){elements[1]=n;strides[0]=8;strides[1]=4;bindings=2;}
 const uint32_t bases[]={aBase,bBase,cBase};
 const HybridLightingBuffer buffers[]{a,b,c};
 for(unsigned i=0;i<bindings;++i){
  gfx::BufferInfo info{};
  const uint64_t end=uint64_t(bases[i])+elements[i],extent=end*strides[i];
  if(end>UINT32_MAX||!buffers[i].handle.valid()||buffers[i].bytes<extent||
     !d.bufferInfo(buffers[i].handle,info)||info.logicalBytes<extent)return false;
  for(unsigned j=0;j<i;++j)if(buffers[i].handle.id==buffers[j].handle.id)return false;
 }
 HybridAoGpuMortonParams p{{count,width,0,0},{aBase,bBase,cBase,0}};
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(unsigned i=0;i<bindings;++i)d.setComputeBuffer(i,buffers[i].handle);
 d.setComputeUniforms(&p,sizeof p);return d.dispatchChecked(count);
}
}
