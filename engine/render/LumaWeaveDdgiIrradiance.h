#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiAtlas.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiIrradianceUniforms {
 uint32_t layout[4]{}; // resolution,stride,columns,probe count
 uint32_t batch[4]{}; // first,updated,rays per probe,reserved
};
static_assert(sizeof(DdgiIrradianceUniforms)==32);
inline std::string ddgiIrradianceSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V2 float2
#define V3 float3
#define V4 float4
#define U2 uint2
#define U4 uint4
)S"):R"S(#version 450
#define V2 vec2
#define V3 vec3
#define V4 vec4
#define U2 uvec2
#define U4 uvec4
)S")+ddgiOctSource(metal)+(metal?AIVERSE_MSL_SOURCE(R"S(
struct U {uint4 layout,batch;};
kernel void ddgiIrradiance(texture2d<float,access::write> atlas [[texture(0)]],
 device const float4* rays [[buffer(0)]],device const float4* radiance [[buffer(1)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define STORE(p,v) atlas.write(v,p)
)S"):R"S(
layout(local_size_x=64) in;
layout(binding=0,rgba16f) writeonly uniform image2D atlas;
layout(std430,binding=12) readonly buffer Rays {vec4 rays[];};
layout(std430,binding=13) readonly buffer Radiance {vec4 radiance[];};
layout(std140,binding=16) uniform U {uvec4 tileLayout,batch;} u;
#define STORE(p,v) imageStore(atlas,ivec2(p),v)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+(metal?" U4 tileLayout=u.layout;\n":" U4 tileLayout=u.tileLayout;\n")+R"S(
 uint stride=tileLayout.y,area=stride*stride;
 if(i>=u.batch.y*area)return;
 uint local=i/area,p=u.batch.x+local;
 if(p>=tileLayout.w)return;
 U2 t=U2(i%stride,(i%area)/stride);
 // Reflect the opposite edge for octahedral seam padding.
 uint r=tileLayout.x;
 U2 s=t;
 if(t.x==0u||t.x==r+1u){s.x=t.x==0u?1u:r;s.y=r+1u-t.y;}
 if(t.y==0u||t.y==r+1u){s.y=t.y==0u?1u:r;s.x=r+1u-s.x;}
 s=clamp(s,U2(1u),U2(r));
 V3 n=ddgiOctDecode((V2(s)-V2(0.5))/float(r));
 V3 sum=V3(0.0);float known=0.0,total=0.0;
 for(uint j=0u;j<u.batch.z;++j){
  uint k=local*u.batch.z+j;
  float w=max(0.0,dot(n,rays[k*2u+1u].xyz));
  V4 l=radiance[k];sum+=l.xyz*w;known+=clamp(l.w,0.0,1.0)*w;total+=w;
 }
 float confidence=total>1e-6?known/total:0.0;
 V3 irradiance=known>1e-6?sum*(3.14159265/known):V3(0.0);
 U2 dst=U2(p%tileLayout.z,p/tileLayout.z)*stride+t;
 STORE(dst,V4(clamp(irradiance,V3(0.0),V3(65504.0)),confidence));
}
#undef STORE
)S";
}
}
