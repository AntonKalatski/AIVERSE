#pragma once
#include "engine/gfx/MetalShaderSource.h"
namespace aiverse::render::hybrid {
inline constexpr char screenTraceMetal[] = AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
#define V4 float4
#define V3 float3
#define V2 float2
#define U2 uint2
#define U uint
#define F float

// Coordinates are base pixels and normalized device depth.
// Atlas levels use explicit XY rectangles, each with ceil-divided extent.
// Returns status (0 miss, 1 hit, 2 budget), t, confidence, visits.
V4 hybridTrace(texture2d<float, access::read> atlas, constant uint4* rects, V3 a,V3 b,U2 extent,U levels,U budget,F thickness,F startT) {
 V3 d=b-a;
 F t=startT;
 U mip=levels-1u;
 for(U i=0u;i<budget;++i) {
  V3 p=a+d*t;
  if(t>=1.0 || p.x<0.0 || p.y<0.0 || p.x>=F(extent.x) || p.y>=F(extent.y)) return V4(0,0,0,F(i));
  U scale=1u<<mip;
  U2 cell=U2(p.xy)/scale;
  V2 edge=V2(cell*scale)+V2(d.x>0.0?F(scale):0.0,d.y>0.0?F(scale):0.0);
  F tx=d.x==0.0?1e20:(edge.x-a.x)/d.x;
  F ty=d.y==0.0?1e20:(edge.y-a.y)/d.y;
  F endT=min(1.0,max(t,min(tx,ty)));
  U2 offset=rects[mip].xy;
  V2 range=atlas.read(cell+offset).rg;
  F z1=a.z+d.z*endT;
  bool overlap=range.x<1.0 && max(p.z,z1)>=range.x && min(p.z,z1)<=range.y+thickness;
  if(overlap && mip>0u){--mip;continue;}
  if(overlap && mip==0u){
   F hit=t;
   if(d.z>0.0) hit=max(t,(range.x-a.z)/d.z);
   if(d.z<0.0) hit=max(t,(range.y+thickness-a.z)/d.z);
   V2 q=(a+d*hit).xy;
   F confidence=clamp(min(min(q.x,q.y),min(F(extent.x)-q.x,F(extent.y)-q.y))/8.0,0.0,1.0);
   return V4(1,hit,confidence,F(i+1u));
  }
  // Small forward bias prevents repeated boundary cells; approximate at grazing angles.
  t=endT+max(1e-7,1e-4/max(1.0,max(abs(d.x),abs(d.y))));
  mip=min(mip+1u,levels-1u);
 }
 return V4(2,0,0,F(budget));
}

)MSL");
inline constexpr char screenTraceGLSL[] = R"GLSL(
#define V4 vec4
#define V3 vec3
#define V2 vec2
#define U2 uvec2
#define U uint
#define F float
#define READ_DEPTH(p) texelFetch(hybridDepthAtlas,ivec2(p),0).rg

// Coordinates are base pixels and normalized device depth.
// Atlas levels use explicit XY rectangles, each with ceil-divided extent.
// Returns status (0 miss, 1 hit, 2 budget), t, confidence, visits.
V4 hybridTrace(uvec4 rects[15], V3 a,V3 b,U2 extent,U levels,U budget,F thickness,F startT) {
 V3 d=b-a;
 F t=startT;
 U mip=levels-1u;
 for(U i=0u;i<budget;++i) {
  V3 p=a+d*t;
  if(t>=1.0 || p.x<0.0 || p.y<0.0 || p.x>=F(extent.x) || p.y>=F(extent.y)) return V4(0,0,0,F(i));
  U scale=1u<<mip;
  U2 cell=U2(p.xy)/scale;
  V2 edge=V2(cell*scale)+V2(d.x>0.0?F(scale):0.0,d.y>0.0?F(scale):0.0);
  F tx=d.x==0.0?1e20:(edge.x-a.x)/d.x;
  F ty=d.y==0.0?1e20:(edge.y-a.y)/d.y;
  F endT=min(1.0,max(t,min(tx,ty)));
  U2 offset=rects[mip].xy;
  V2 range=READ_DEPTH(cell+offset);
  F z1=a.z+d.z*endT;
  bool overlap=range.x<1.0 && max(p.z,z1)>=range.x && min(p.z,z1)<=range.y+thickness;
  if(overlap && mip>0u){--mip;continue;}
  if(overlap && mip==0u){
   F hit=t;
   if(d.z>0.0) hit=max(t,(range.x-a.z)/d.z);
   if(d.z<0.0) hit=max(t,(range.y+thickness-a.z)/d.z);
   V2 q=(a+d*hit).xy;
   F confidence=clamp(min(min(q.x,q.y),min(F(extent.x)-q.x,F(extent.y)-q.y))/8.0,0.0,1.0);
   return V4(1,hit,confidence,F(i+1u));
  }
  // Small forward bias prevents repeated boundary cells; approximate at grazing angles.
  t=endT+max(1e-7,1e-4/max(1.0,max(abs(d.x),abs(d.y))));
  mip=min(mip+1u,levels-1u);
 }
 return V4(2,0,0,F(budget));
}

#undef READ_DEPTH
#undef V4
#undef V3
#undef V2
#undef U2
#undef U
#undef F
)GLSL";
}
