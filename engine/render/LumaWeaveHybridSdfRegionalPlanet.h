#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridSdfPlanetPrecision.h"
#include "LumaWeaveHybridSdfHeightDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) SdfRegionalPlanetParams {
 float originVoxel[4],radial[4],offset[4];
 float right[4],up[4],forward[4]; // local basis in planet axes
 float grid[4]; // face UV origin xy, UV spacing, angular slope
 float settings[4]; // minimum radius, total conservative error
 uint32_t counts[4]; // side, samples, width, height
 uint32_t face[4];
};
static_assert(sizeof(SdfRegionalPlanetParams)==160);
inline constexpr char sdfRegionalPlanetBody[]=R"S(
 if(i>=counts.y)return;
 outputValues[i]=vec2(-1.0,-1.0);
 uint n=counts.x;
 vec3 p=originVoxel.xyz+(vec3(i%n,(i/n)%n,i/(n*n))-1.0)*originVoxel.w;
 vec3 q=up.xyz+(right.xyz*p.x+up.xyz*p.y+forward.xyz*p.z)/radial.w;
 float r=length(q)*radial.w;
 if(!(r>0.0&&r<3.402823e38))return;
 vec2 uv;float den;
 switch(face.x){
 case 0u:den=q.x;uv=vec2(-q.z,q.y);break;
 case 1u:den=-q.x;uv=vec2(q.z,q.y);break;
 case 2u:den=q.y;uv=vec2(q.x,-q.z);break;
 case 3u:den=-q.y;uv=vec2(q.x,q.z);break;
 case 4u:den=q.z;uv=vec2(q.x,q.y);break;
 default:den=-q.z;uv=vec2(-q.x,q.y);break;
 }
 if(!(den>0.0))return;
 uv=(uv/den-grid.xy)/grid.z;
 if(!(uv.x>=0.0&&uv.y>=0.0&&uv.x<=float(counts.z-1u)&&uv.y<=float(counts.w-1u)))return;
 uint x=min(uint(uv.x),counts.z-2u),y=min(uint(uv.y),counts.w-2u);
 uint k=y*counts.z+x;vec2 f=uv-vec2(x,y);
 float h=mix(mix(heights[k],heights[k+1u],f.x),mix(heights[k+counts.z],heights[k+counts.z+1u],f.x),f.y);
 float gap=abs(regionalRadialOffset(p,radial,offset)-h);
 float scale=1.0+1.570796327*(grid.w/sqrt(r)/sqrt(settings.x));
 float lo=max(0.0,gap-settings.y)/scale,hi=gap+settings.y;
 if(lo>=0.0&&hi>=lo&&hi<3.402823e38&&scale<3.402823e38)outputValues[i]=vec2(lo,hi);
)S";
inline std::string sdfRegionalPlanetGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Input{float heights[];};
layout(std430,binding=1) writeonly buffer Output{vec2 outputValues[];};
layout(std140,binding=8) uniform Params{vec4 originVoxel,radial,offset,right,up,forward,grid,settings;uvec4 counts,face;};
)S")+sdfPlanetPrecisionMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+sdfRegionalPlanetBody+"}";
}
inline std::string sdfRegionalPlanetMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
struct Params{float4 originVoxel,radial,offset,right,up,forward,grid,settings;uint4 counts,face;};
)S"))+sdfPlanetPrecisionMath+AIVERSE_MSL_SOURCE(R"S(
kernel void generateRegionalPlanet(const device float* heights [[buffer(0)]],device float2* outputValues [[buffer(1)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 float4 originVoxel=u.originVoxel,radial=u.radial,offset=u.offset,right=u.right,up=u.up,forward=u.forward,grid=u.grid,settings=u.settings;
 uint4 counts=u.counts,face=u.face;
)S")+sdfRegionalPlanetBody+"}";
}
inline gfx::ComputeHandle createSdfRegionalPlanetPipeline(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=sdfRegionalPlanetMetal(),g=sdfRegionalPlanetGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Regional planet SDF";d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;
 return dev.createCompute(d);
}
inline bool dispatchSdfRegionalPlanet(gfx::Device& dev,gfx::ComputeHandle p,const SdfHeightBuffers& b,const SdfRegionalPlanetParams& u,uint64_t budget){
 uint64_t n=u.counts[0],w=u.counts[2],h=u.counts[3];
 if(!p.valid()||!dev.supportsCompute()||!dev.gpuHealthy()||!b.heights.valid()||!b.output.valid()||b.heights.id==b.output.id||
 n<7||n>35||w<2||h<2||w*h>UINT32_MAX||w*h>b.heightBytes/4||n*n*n!=u.counts[1]||u.counts[1]>budget||u.counts[1]>b.outputBytes/8||u.face[0]>5)return false;
 for(auto a:{u.originVoxel,u.radial,u.offset,u.right,u.up,u.forward,u.grid,u.settings})for(unsigned i=0;i<4;++i)if(!std::isfinite(a[i]))return false;
 if(u.originVoxel[3]<=0||u.radial[3]<=0||u.grid[2]<=0||u.grid[3]<0||u.settings[0]<=0||u.settings[1]<0)return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 dev.setComputeBuffer(0,b.heights);dev.setComputeBuffer(1,b.output);dev.setComputeUniforms(&u,sizeof u);return dev.dispatchChecked(u.counts[1]);
}
}
