#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiAtlas.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiVisibilityUniforms {
 uint32_t tile[4]{},batch[4]{};
 float params[4]{}; // trace distance, directional exponent
};
static_assert(sizeof(DdgiVisibilityUniforms)==48);
inline std::string ddgiVisibilitySource(bool metal){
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
struct U {uint4 tile,batch;float4 params;};
kernel void ddgiVisibility(texture2d<float,access::write> atlas [[texture(0)]],
 device const float4* rays [[buffer(0)]],device const float4* hits [[buffer(1)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define STORE(p,v) atlas.write(v,p)
)S"):R"S(
layout(local_size_x=64) in;
layout(binding=0,rgba16f) writeonly uniform image2D atlas;
layout(std430,binding=12) readonly buffer Rays {vec4 rays[];};
layout(std430,binding=13) readonly buffer Hits {vec4 hits[];};
layout(std140,binding=16) uniform U {uvec4 tile,batch;vec4 params;} u;
#define STORE(p,v) imageStore(atlas,ivec2(p),v)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 uint stride=u.tile.y,area=stride*stride,r=u.tile.x;
 if(i>=u.batch.y*area)return;
 uint local=i/area,p=u.batch.x+local;if(p>=u.tile.w)return;
 U2 t=U2(i%stride,(i%area)/stride),s=t;
 if(t.x==0u||t.x==r+1u){s.x=t.x==0u?1u:r;s.y=r+1u-t.y;}
 if(t.y==0u||t.y==r+1u){s.y=t.y==0u?1u:r;s.x=r+1u-s.x;}
 s=clamp(s,U2(1u),U2(r));
 V3 n=ddgiOctDecode((V2(s)-V2(0.5))/float(r));
 float m1=0.0,m2=0.0,known=0.0,total=0.0;
 for(uint j=0u;j<u.batch.z;++j){
  uint k=local*u.batch.z+j;
  float w=pow(max(0.0,dot(n,rays[k*2u+1u].xyz)),u.params.y);
  total+=w;V4 h=hits[k*2u];
  if(h.y!=1.0&&h.y!=2.0)continue;
  float d=h.y==2.0?1.0:clamp(h.x/u.params.x,0.0,1.0);
  m1+=w*d;m2+=w*d*d;known+=w;
 }
 V4 v=V4(0.0);
 if(known>1e-6&&total>1e-6)v=V4(m1/known,m2/known,0.0,known/total);
 STORE(U2(p%u.tile.z,p/u.tile.z)*stride+t,v);
}
#undef STORE
)S";
}
inline std::string ddgiVisibilityWeightSource(bool metal){
 return std::string(metal?"#define M4 float4\n#define MF static\n":"#define M4 vec4\n#define MF\n")+R"S(
MF float ddgiVisibilityWeight(M4 moments,float distanceNormalized,float minVariance,float exponent){
 if(moments.w<=0.0||distanceNormalized>1.0)return 0.0;
 float delta=max(0.0,distanceNormalized-moments.x);
 float variance=max(minVariance,moments.y-moments.x*moments.x);
 float bound=variance/max(variance+delta*delta,1e-8);
 return clamp(moments.w,0.0,1.0)*pow(clamp(bound,0.0,1.0),exponent);
}
#undef M4
#undef MF
)S";
}
}
