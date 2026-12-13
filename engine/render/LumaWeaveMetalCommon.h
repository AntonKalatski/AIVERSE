// Shared Metal source structs and direct candidate evaluation for both
// explicit-receiver and future screen-space LumaWeave compute shaders.
// The GI BVH is defined once by GiGpuBvhMetalShader.h, not here.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
#define AIVERSE_MSL_LUMAWEAVE_COMMON ""
#else
#define AIVERSE_MSL_LUMAWEAVE_COMMON \
    "\n" \
    "struct LumaLight {\n" \
    "    float4 positionRadius, colorIntensity, directionCone, settings;\n" \
    "    uint4 identity; // key lo, key hi, kind, indirect-GI flag\n" \
    "};\n" \
    "struct LumaCell {uint first,count,total,flags;};\n" \
    "struct LumaReceiver {float4 worldPosition, normal;};\n" \
    "struct LumaParams {\n" \
    "    float4 origin, cellSize;\n" \
    "    uint4 dims;    // number of cells x,y,z,total\n" \
    "    uint4 limits;  // sources, fast references, receiver count, samples per receiver\n" \
    "    uint4 control; // BVH node count, RNG frame seed, texture width, reserved\n" \
    "};\n" \
    "// Kinds 0 point, 1 spot, 2 sphere, 3 tube. Area lights use the\n" \
    "// representative point: the tube's closest axis point (a sphere's\n" \
    "// diffuse irradiance equals its centre's); settings.w = source radius\n" \
    "// keeps the falloff finite inside the emitter.\n" \
    "static float3 lumaLightPoint(LumaLight l,float3 receiver) {\n" \
    "    float3 c=l.positionRadius.xyz;\n" \
    "    if(l.identity.z!=3u)return c;\n" \
    "    float h=l.directionCone.w;\n" \
    "    return c+l.directionCone.xyz*clamp(dot(receiver-c,l.directionCone.xyz),-h,h);\n" \
    "}\n" \
    "static float lumaSourceRadius(LumaLight l) {\n" \
    "    return l.identity.z>=2u?l.settings.w:0.0f;\n" \
    "}\n" \
    "static float3 directUnshadowed(LumaLight l,float3 receiver,float3 normal) {\n" \
    "    float3 toLight=lumaLightPoint(l,receiver)-receiver;\n" \
    "    float d2=dot(toLight,toLight);\n" \
    "    float radius=l.positionRadius.w;\n" \
    "    if(d2<=.0001f || d2>=radius*radius || l.colorIntensity.w<=0.0f)\n" \
    "        return float3(0.0);\n" \
    "    float d=sqrt(d2);\n" \
    "    float3 L=toLight/d;\n" \
    "    float sr=lumaSourceRadius(l);\n" \
    "    d2=max(d2,sr*sr);\n" \
    "    float ndl=max(0.0f,dot(normal,L));\n" \
    "    if(ndl==0.0f)return float3(0.0);\n" \
    "    float angular=1.0f;\n" \
    "    if(l.identity.z==1u) {\n" \
    "        float cone=dot(l.directionCone.xyz,-L);\n" \
    "        float outer=l.directionCone.w;\n" \
    "        if(cone<=outer)return float3(0.0);\n" \
    "        float inner=l.settings.x;\n" \
    "        if(inner>outer)angular=clamp((cone-outer)/(inner-outer),0.0f,1.0f);\n" \
    "    }\n" \
    "    float attenuation=1.0f-d2/(radius*radius);\n" \
    "    attenuation=attenuation*attenuation/(1.0f+d2);\n" \
    "    return l.colorIntensity.xyz*(l.colorIntensity.w*ndl*angular*attenuation);\n" \
    "}\n" \
    "static float importance(float3 rgb,float bias) {\n" \
    "    return max(0.0f,dot(rgb,float3(.2126f,.7152f,.0722f)))*bias;\n" \
    "}\n" \
    "static uint nextRandom(thread uint& seed) {\n" \
    "    // Minimal reproducible shader RNG, not bit-identical to CPU SplitMix64.\n" \
    "    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;\n" \
    "    return seed;\n" \
    "}\n" \
    "// Shadow-ray target on an area source: a uniform point along a tube, plus a point in the sphere of its\n" \
    "// source radius, fresh each frame. Still one ray per light, so area lights cast one continuous soft\n" \
    "// penumbra (resolved by the temporal pass) instead of hard copies from their centre or nearest point.\n" \
    "static float3 lumaShadowTarget(LumaLight l,float3 receiver,thread uint& rng) {\n" \
    "    float3 c=lumaLightPoint(l,receiver);\n" \
    "    if(l.identity.z==3u) {\n" \
    "        const float t=float(nextRandom(rng))*(2.0f/4294967296.0f)-1.0f;\n" \
    "        c=l.positionRadius.xyz+l.directionCone.xyz*(t*l.directionCone.w);\n" \
    "    }\n" \
    "    const float sr=lumaSourceRadius(l);\n" \
    "    if(sr>0.0f) {\n" \
    "        const float z=float(nextRandom(rng))*(2.0f/4294967296.0f)-1.0f;\n" \
    "        const float a=float(nextRandom(rng))*(6.283185307f/4294967296.0f);\n" \
    "        const float r=sqrt(max(0.0f,1.0f-z*z))*sr;\n" \
    "        c+=float3(r*cos(a),z*sr,r*sin(a));\n" \
    "    }\n" \
    "    return c;\n" \
    "}\n" \
    "// Same target from three given uniforms (stratified sampling, e.g. the R2 sequence below).\n" \
    "static float3 lumaShadowTargetU(LumaLight l,float3 receiver,float3 u) {\n" \
    "    float3 c=lumaLightPoint(l,receiver);\n" \
    "    if(l.identity.z==3u)c=l.positionRadius.xyz+l.directionCone.xyz*((u.x*2.0f-1.0f)*l.directionCone.w);\n" \
    "    const float sr=lumaSourceRadius(l);\n" \
    "    if(sr>0.0f) {\n" \
    "        const float z=u.y*2.0f-1.0f,a=u.z*6.283185307f,r=sqrt(max(0.0f,1.0f-z*z))*sr;\n" \
    "        c+=float3(r*cos(a),z*sr,r*sin(a));\n" \
    "    }\n" \
    "    return c;\n" \
    "}\n" \
    "// R2 low-discrepancy points (Roberts): consecutive indices fill the unit cube evenly.\n" \
    "static float3 lumaR2(uint n) {\n" \
    "    return fract(float3(.5f)+float3(.8191725134f,.6710436067f,.5497004779f)*float(n));\n" \
    "}\n"
#endif
