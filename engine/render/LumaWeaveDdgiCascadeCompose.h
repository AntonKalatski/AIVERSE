#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiSampleDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiComposeUniforms {
 float originSpacing[4]{},params[4]{}; // fade cells
 uint32_t dims[4]{},identity[4]{};
};
static_assert(sizeof(DdgiComposeUniforms)==64);
inline std::string ddgiComposeSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V3 float3
#define V4 float4
#define U3 uint3
#define MATCH(a,b) all((a)==(b))
struct Query {float4 position,normal,outgoing;uint4 metadata;};
struct U {float4 originSpacing,params;uint4 dims,identity;};
kernel void ddgiCompose(device const Query* queries [[buffer(0)]],device const float4* fine [[buffer(1)]],
 device const float4* coarse [[buffer(2)]],device float4* dst [[buffer(3)]],constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
#define V3 vec3
#define V4 vec4
#define U3 uvec3
#define MATCH(a,b) all(equal(a,b))
struct Query {vec4 position,normal,outgoing;uvec4 metadata;};
layout(local_size_x=64) in;
layout(std430,binding=12) readonly buffer Queries {Query queries[];};
layout(std430,binding=13) readonly buffer Fine {vec4 fine[];};
layout(std430,binding=14) readonly buffer Coarse {vec4 coarse[];};
layout(std430,binding=15) writeonly buffer Dst {vec4 dst[];};
layout(std140,binding=16) uniform U {vec4 originSpacing,params;uvec4 dims,identity;} u;
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.dims.w)return;
 Query q=queries[i];dst[i]=V4(0.0);
 if(q.position.w<=0.0||!MATCH(q.metadata.yzw,u.identity.xyz))return;
 V3 c=(q.position.xyz-u.originSpacing.xyz)/u.originSpacing.w;
 V3 e=min(c,V3(u.dims.xyz-U3(1u))-c);
 float edge=clamp(min(e.x,min(e.y,e.z))/u.params.x,0.0,1.0);
 edge=edge*edge*(3.0-2.0*edge);
 V4 f=fine[i],g=coarse[i];
 float a=edge*clamp(f.w,0.0,1.0),b=(1.0-a)*clamp(g.w,0.0,1.0);
 if(a+b>1e-6)dst[i]=V4((f.xyz*a+g.xyz*b)/(a+b),clamp(a+b,0.0,1.0));
}
)S";
}
inline gfx::ComputeHandle createDdgiComposePipeline(gfx::Device& d){
 if(!d.supportsCompute()||!d.gpuHealthy()||(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=ddgiComposeSource(true),g=ddgiComposeSource(false);
 gfx::ComputeDesc desc{};desc.msl=m.c_str();desc.glsl=g.c_str();desc.label="DDGI cascade compose";
 desc.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return d.createCompute(desc);
}
// Compose from coarsest to finest, with distinct output and initialized inputs.
inline bool dispatchDdgiCompose(gfx::Device& d,gfx::ComputeHandle pipeline,gfx::BufferHandle queries,
 gfx::BufferHandle fine,gfx::BufferHandle coarse,gfx::BufferHandle dst,const DdgiVolume& volume,
 uint32_t gridSlot,uint32_t count,uint32_t capacity,float fadeCells){
 gfx::BufferHandle h[]={queries,fine,coarse,dst};
 for(int i=0;i<4;++i){if(!h[i].valid())return false;for(int j=0;j<i;++j)if(h[i].id==h[j].id)return false;}
 if(!pipeline.valid()||!count||count>capacity||!volume.revision()||!std::isfinite(fadeCells)||fadeCells<=0||!d.gpuHealthy())return false;
 DdgiComposeUniforms u{};auto& v=volume.desc();
 for(int i=0;i<3;++i){u.dims[i]=v.dimensions[i];u.originSpacing[i]=float(v.origin[i]);if(u.dims[i]<2||!std::isfinite(u.originSpacing[i]))return false;}
 u.originSpacing[3]=float(v.spacing);if(!std::isfinite(u.originSpacing[3])||u.originSpacing[3]<=0)return false;
 u.dims[3]=count;u.params[0]=fadeCells;u.identity[0]=gridSlot;u.identity[1]=uint32_t(volume.revision());u.identity[2]=uint32_t(volume.revision()>>32);
 if(!d.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 for(int i=0;i<4;++i)d.setComputeBuffer(i,h[i]);
 d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(count,1);
}
}
