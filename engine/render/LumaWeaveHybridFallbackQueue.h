#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include <string>
#include <cstdint>
namespace aiverse::render::hybrid {
struct alignas(16) FallbackQueueUniforms {
 uint32_t extent[4]{}; // width,height,capacity,reserved
 float params[4]{}; // minimum screen confidence
};
static_assert(sizeof(FallbackQueueUniforms)==32);
// Counter must be reset to zero in ordered GPU work before dispatch.
// Queue records: origin, direction, source index (uint4).
inline std::string fallbackQueueSource(bool metal){
 if(metal)return AIVERSE_MSL_SOURCE(R"S(
#include <metal_stdlib>
using namespace metal;
struct U {uint4 extent;float4 params;};
struct Record {float4 origin,direction;uint4 source;};
kernel void fallbackQueue(texture2d<float,access::read> screen [[texture(4)]],
 device const float4* rays [[buffer(0)]],device Record* queue [[buffer(1)]],
 device atomic_uint* counter [[buffer(2)]],constant U& u [[buffer(8)]],
 uint i [[thread_position_in_grid]]){
 if(i>=u.extent.x*u.extent.y)return;
 float4 o=rays[i*2u],d=rays[i*2u+1u];
 if(o.w<=0.0||d.w<=0.0)return;
 float4 h=screen.read(uint2(i%u.extent.x,i/u.extent.x));
 if(h.x==1.0&&h.w>=u.params.x)return;
 uint slot=atomic_fetch_add_explicit(counter,1u,memory_order_relaxed);
 if(slot>=u.extent.z)return;
 queue[slot]={o,d,uint4(i,0,0,0)};
}
)S");
 return R"S(#version 450
layout(local_size_x=64) in;
layout(binding=4) uniform sampler2D screenHit;
layout(std430,binding=12) readonly buffer Rays {vec4 rays[];};
struct Record {vec4 origin,direction;uvec4 source;};
layout(std430,binding=13) writeonly buffer Queue {Record queue[];};
layout(std430,binding=14) buffer Counter {uint counter;};
layout(std140,binding=16) uniform U {uvec4 extent;vec4 params;} u;
void main(){
 uint i=gl_GlobalInvocationID.x;
 if(i>=u.extent.x*u.extent.y)return;
 vec4 o=rays[i*2u],d=rays[i*2u+1u];
 if(o.w<=0.0||d.w<=0.0)return;
 vec4 h=texelFetch(screenHit,ivec2(i%u.extent.x,i/u.extent.x),0);
 if(h.x==1.0&&h.w>=u.params.x)return;
 uint slot=atomicAdd(counter,1u);
 if(slot>=u.extent.z)return;
 queue[slot]=Record(o,d,uvec4(i,0,0,0));
}
)S";
}
}
