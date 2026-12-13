#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveDdgiAtlas.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiTemporalUniforms {
 uint32_t extent[4]{}; // width,height,reset,visibility mode
 uint32_t tile[4]{}; // stride,columns,first updated,updated count
 float params[4]{}; // hysteresis, change threshold, fast hysteresis, unknown decay
};
static_assert(sizeof(DdgiTemporalUniforms)==48);
inline std::string ddgiTemporalSource(bool metal){
 return std::string(metal?AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
#define V4 float4
#define U2 uint2
#define FN static
)S"):R"S(#version 450
#define V4 vec4
#define U2 uvec2
#define FN
)S")+R"S(
FN V4 ddgiBlend(V4 old,V4 fresh,V4 p,bool reset,bool visibility){
 if(reset||old.w<=0.0)return fresh;
 if(fresh.w<=0.0)return V4(old.xyz,old.w*p.w);
 float change=length(fresh.xyz-old.xyz)/max(length(old.xyz),0.001);
 float h=change>p.y?min(p.x,p.z):p.x;
 float a=h*clamp(old.w,0.0,1.0),b=(1.0-h)*clamp(fresh.w,0.0,1.0);
 V4 result=V4((old.xyz*a+fresh.xyz*b)/max(a+b,1e-8),clamp(a+b,0.0,1.0));
 if(visibility){result.x=clamp(result.x,0.0,1.0);result.y=clamp(result.y,result.x*result.x,1.0);}
 return result;
}
)S"+(metal?AIVERSE_MSL_SOURCE(R"S(
struct U {uint4 extent,tile;float4 params;};
kernel void ddgiTemporal(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> history [[texture(4)]],
 texture2d<float,access::read> fresh [[texture(5)]],
 constant U& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
#define OLD(p) history.read(p)
#define NEW(p) fresh.read(p)
#define STORE(p,v) dst.write(v,p)
)S"):R"S(
layout(local_size_x=64) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D historyAtlas;
layout(binding=5) uniform sampler2D freshAtlas;
layout(std140,binding=16) uniform U {uvec4 extent,tile;vec4 params;} u;
#define OLD(p) texelFetch(historyAtlas,ivec2(p),0)
#define NEW(p) texelFetch(freshAtlas,ivec2(p),0)
#define STORE(p,v) imageStore(dst,ivec2(p),v)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+R"S(
 if(i>=u.extent.x*u.extent.y)return;
 U2 p=U2(i%u.extent.x,i/u.extent.x);
 uint probe=p.x/u.tile.x+(p.y/u.tile.x)*u.tile.y;
 bool updated=probe>=u.tile.z&&probe-u.tile.z<u.tile.w;
 V4 old=V4(0.0);if(u.extent.z==0u)old=OLD(p);
 V4 result=old;
 if(updated)result=ddgiBlend(old,NEW(p),u.params,u.extent.z!=0u,u.extent.w!=0u);
 STORE(p,result);
}
#undef OLD
#undef NEW
#undef STORE
)S";
}
}
