// Shared world/normal reconstruction + param contract for LumaWeave fullscreen
// direct resolve and its separate temporal/spatial denoiser.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_COMMON ""
#else
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_COMMON \
    "\n" \
    "struct LumaScreenParams {\n" \
    "    float4x4 invVP;\n" \
    "    float4 eye;                 // xyz world, w=texture-Y inverted relative to NDC\n" \
    "    float4 resolution;          // output W/H, scene W/H\n" \
    "    float4 origin,cellSize;\n" \
    "    uint4 dims;                 // nx,ny,nz,count\n" \
    "    uint4 limits;               // lightCount,csr refs,receiverCount,sampleCount\n" \
    "    uint4 control;              // BVH nodes, temporal seed, output width, reserved\n" \
    "    float4x4 prevVP;            // Exact half-res shadows: the view of the previous ratio pass\n" \
    "    float4 prevEye;             // its eye; w = 1 when its ratio is history for this one\n" \
    "};\n" \
    "constexpr sampler lumaDepthSampler(coord::normalized,filter::nearest,\n" \
    "                                    address::clamp_to_edge);\n" \
    "static float depthAt(depth2d<float> depth,float2 projectedUv,bool flipY) {\n" \
    "    float2 readUv=flipY?float2(projectedUv.x,1.0f-projectedUv.y):projectedUv;\n" \
    "    return depth.sample(lumaDepthSampler,clamp(readUv,float2(0),float2(1)));\n" \
    "}\n" \
    "static float3 lumaWorld(float2 uv,float depth,constant LumaScreenParams& p) {\n" \
    "    float4 h=p.invVP*float4(uv*2.0f-1.0f,depth,1.0f);\n" \
    "    return h.xyz/max(abs(h.w),1e-8f)*(h.w<0?-1.0f:1.0f);\n" \
    "}\n" \
    "static float3 lumaNormal(float2 uv,float center,depth2d<float> depth,\n" \
    "                         constant LumaScreenParams& p) {\n" \
    "    float2 dx=float2(1.0f/max(p.resolution.z,1.0f),0.0f);\n" \
    "    float2 dy=float2(0.0f,1.0f/max(p.resolution.w,1.0f));\n" \
    "    float3 origin=lumaWorld(uv,center,p);\n" \
    "    float3 tangent=lumaWorld(clamp(uv+dx,0.0f,1.0f),\n" \
    "              depthAt(depth,uv+dx,p.eye.w>0.5f),p)-origin;\n" \
    "    float3 bitangent=lumaWorld(clamp(uv+dy,0.0f,1.0f),\n" \
    "              depthAt(depth,uv+dy,p.eye.w>0.5f),p)-origin;\n" \
    "    float3 n=cross(tangent,bitangent);\n" \
    "    float length2=dot(n,n);\n" \
    "    if(length2<1e-10f)return float3(0,1,0);\n" \
    "    n*=rsqrt(length2);\n" \
    "    if(dot(n,p.eye.xyz-origin)<0.0f)n=-n;\n" \
    "    return n;\n" \
    "}\n" \
    "// Exact estimator, half-resolution shadows (limits.y; LumaWeaveScreenMetal::setExactShadowDownsample):\n" \
    "// 1 = one representative pixel per 2x2 block (rotating with the frame seed) writes the luminance-weighted\n" \
    "// visibility of its shadow-casting lights (x, -1 = none) and its eye distance (y); 2 = the full-resolution\n" \
    "// pass shades every light and scales the shadow casters by that ratio, filtered by distance agreement;\n" \
    "// where no neighbour agrees (edges, thin geometry) it traces its own rays as before.\n" \
    "static uint2 lumaShadowOffset(constant LumaScreenParams& p) {\n" \
    "    return uint2(p.control.y&1u,(p.control.y>>1)&1u);\n" \
    "}\n" \
    "static float lumaShadowRatio(texture2d<float> ratio,uint2 pixel,float dist,constant LumaScreenParams& p) {\n" \
    "    const int2 size=int2(ratio.get_width(),ratio.get_height());\n" \
    "    const float2 h=(float2(pixel)-float2(lumaShadowOffset(p)))*.5f;\n" \
    "    const int2 b=int2(floor(h));\n" \
    "    const float2 f=h-float2(b);\n" \
    "    const float tolerance=.02f*dist+.02f;\n" \
    "    float sum=0.0f,weight=0.0f;\n" \
    "    // 4x4 half-resolution taps under a tent of radius 1.5 (3 full pixels): the jittered area-light\n" \
    "    // rays of neighbouring blocks average out instead of printing 2x2 grain.\n" \
    "    for(int k=0;k<16;++k) {\n" \
    "        const int2 o=int2(k&3,k>>2)-int2(1);\n" \
    "        const float4 s=ratio.read(uint2(clamp(b+o,int2(0),size-int2(1))));\n" \
    "        const float2 t=max(float2(0.0f),1.5f-abs(float2(o)-f));\n" \
    "        const float w=t.x*t.y+.001f;\n" \
    "        if(s.x>=0.0f && abs(s.y-dist)<tolerance){sum+=s.x*w;weight+=w;}\n" \
    "    }\n" \
    "    return weight>.05f?sum/weight:-1.0f;\n" \
    "}\n"
#endif
