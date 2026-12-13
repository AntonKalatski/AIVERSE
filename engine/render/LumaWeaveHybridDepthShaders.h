#pragma once
#include "engine/gfx/MetalShaderSource.h"
namespace aiverse::render::hybrid {
inline constexpr char depthMetal[] = AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
kernel void hybridDepthInit(texture2d<float, access::read> src [[texture(0)]],
 texture2d<float, access::write> dst [[texture(1)]],
 constant uint& reversedZ [[buffer(0)]], uint2 p [[thread_position_in_grid]]) {
 if(any(p >= uint2(dst.get_width(),dst.get_height()))) return;
 float z=src.read(p).r;
 z=reversedZ ? 1.0f-z : z;
 dst.write(float4(z,z,0,0),p);
}
kernel void hybridDepthReduce(texture2d<float, access::read> src [[texture(0)]],
 texture2d<float, access::write> dst [[texture(1)]],
 uint2 p [[thread_position_in_grid]]) {
 if(any(p >= uint2(dst.get_width(),dst.get_height()))) return;
 float2 range=float2(1,0);
 uint2 size=uint2(src.get_width(),src.get_height());
 for(uint y=0;y<2;++y) for(uint x=0;x<2;++x) {
   uint2 q=p*2+uint2(x,y);
   if(all(q<size)) { float2 d=src.read(q).rg; range=float2(min(range.x,d.x),max(range.y,d.y)); }
 }
 dst.write(float4(range,0,0),p);
}
)MSL");
inline constexpr char depthInitGLSL[] = R"GLSL(
#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(set=0,binding=0) uniform sampler2D src;
layout(set=0,binding=1,rg32f) writeonly uniform image2D dst;
layout(push_constant) uniform Params { uint reversedZ; } params;
void main(){
 ivec2 p=ivec2(gl_GlobalInvocationID.xy);
 if(any(greaterThanEqual(p,imageSize(dst)))) return;
 float z=texelFetch(src,p,0).r;
 if(params.reversedZ!=0u) z=1.0-z;
 imageStore(dst,p,vec4(z,z,0,0));
}
)GLSL";
inline constexpr char depthReduceGLSL[] = R"GLSL(
#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(set=0,binding=0) uniform sampler2D src;
layout(set=0,binding=1,rg32f) writeonly uniform image2D dst;
void main(){
 ivec2 p=ivec2(gl_GlobalInvocationID.xy);
 if(any(greaterThanEqual(p,imageSize(dst)))) return;
 vec2 r=vec2(1,0);
 ivec2 size=textureSize(src,0);
 for(int y=0;y<2;++y) for(int x=0;x<2;++x){
  ivec2 q=p*2+ivec2(x,y);
  if(all(lessThan(q,size))){vec2 d=texelFetch(src,q,0).rg;r=vec2(min(r.x,d.x),max(r.y,d.y));}
 }
 imageStore(dst,p,vec4(r,0,0));
}
)GLSL";
}
