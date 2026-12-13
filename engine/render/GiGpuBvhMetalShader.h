// Shared Metal BVH ray query for both Hybrid Dynamic GI and LumaWeave direct shadows.
// C++ buffer layouts live in GiGpuBvh.h. This literal is intentionally expanded
// in both compute shaders; do NOT maintain two independent intersection copies.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GiGpuBvhMetalReliefShader.h"
#include "GiGpuBvhMetalTerrainShader.h"
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
#define AIVERSE_MSL_GI_BVH_RAYQUERY ""
#else
#define AIVERSE_MSL_GI_BVH_RAYQUERY \
    "\n" \
    "struct Tri {\n" \
    "    float4 a, b, c, albedo;\n" \
    "};\n" \
    "struct Node {\n" \
    "    float4 lo, hi;\n" \
    "    uint4 meta; // left, right, first, count; count > 0 means leaf\n" \
    "};\n" \
    "\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "static uint alphaWord(device const Node* nodes,uint nodeCount,uint index) {\n" \
    "    return nodes[nodeCount+1u+index/4u].meta[index%4u];\n" \
    "}\n" \
    "static float alphaFloat(device const Node* nodes,uint nodeCount,uint index) {\n" \
    "    return as_type<float>(alphaWord(nodes,nodeCount,index));\n" \
    "}\n" \
    "static int alphaAddress(int i,int extent,bool repeat) {\n" \
    "    if(!repeat)return clamp(i,0,extent-1);\n" \
    "    int m=i%extent;return m<0?m+extent:m;\n" \
    "}\n" \
    "static float alphaTexel(device const Node* nodes,uint nodeCount,uint level,int x,int y,uint flags) {\n" \
    "    uint w=alphaWord(nodes,nodeCount,level),h=alphaWord(nodes,nodeCount,level+1u);\n" \
    "    x=alphaAddress(x,int(w),(flags&4u)!=0u);\n" \
    "    y=alphaAddress(y,int(h),(flags&8u)!=0u);\n" \
    "    uint index=uint(y)*w+uint(x);\n" \
    "    uint bits=alphaWord(nodes,nodeCount,alphaWord(nodes,nodeCount,level+2u)+index/4u);\n" \
    "    return float((bits>>(8u*(index%4u)))&255u)*(1.0f/255.0f);\n" \
    "}\n" \
    "static float alphaLevel(device const Node* nodes,uint nodeCount,uint level,float2 uv,uint flags) {\n" \
    "    uv.x=(flags&4u)!=0u?uv.x-floor(uv.x):clamp(uv.x,0.0f,1.0f);\n" \
    "    uv.y=(flags&8u)!=0u?uv.y-floor(uv.y):clamp(uv.y,0.0f,1.0f);\n" \
    "    float2 dim=float2(float(alphaWord(nodes,nodeCount,level)),float(alphaWord(nodes,nodeCount,level+1u)));\n" \
    "    if((flags&3u)==0u) {\n" \
    "        int2 i=int2(floor(uv*dim));\n" \
    "        return alphaTexel(nodes,nodeCount,level,i.x,i.y,flags);\n" \
    "    }\n" \
    "    float2 pos=uv*dim-0.5f;\n" \
    "    int2 i=int2(floor(pos));float2 f=pos-float2(i);\n" \
    "    float a=mix(alphaTexel(nodes,nodeCount,level,i.x,i.y,flags),alphaTexel(nodes,nodeCount,level,i.x+1,i.y,flags),f.x);\n" \
    "    float b=mix(alphaTexel(nodes,nodeCount,level,i.x,i.y+1,flags),alphaTexel(nodes,nodeCount,level,i.x+1,i.y+1,flags),f.x);\n" \
    "    return mix(a,b,f.y);\n" \
    "}\n" \
    "// Explicit ray-cone policy: world-space receiver footprint grows toward\n" \
    "// the source radius. Estimate projected UV gradients on the hit plane.\n" \
    "static float alphaMip(float3 e1,float3 e2,float3 direction,float2 du,float2 dv,float2 dim,\n" \
    "                   float hit,float limit,float2 cone) {\n" \
    "    float3 n=cross(e1,e2);float n2=dot(n,n);\n" \
    "    if(n2<=1e-20f)return 0.0f;\n" \
    "    float3 gu=(cross(e2,n)*du.x+cross(n,e1)*dv.x)/n2;\n" \
    "    float3 gv=(cross(e2,n)*du.y+cross(n,e1)*dv.y)/n2;\n" \
    "    float radius=mix(max(cone.x,0.0f),max(cone.y,0.0f),clamp(hit/max(limit,1e-6f),0.0f,1.0f));\n" \
    "    float oblique=max(abs(dot(n,direction))/sqrt(n2),0.1f);\n" \
    "    float rho=radius*2.0f*max(length(gu)*dim.x,length(gv)*dim.y)/oblique;\n" \
    "    return isfinite(rho)?log2(max(1.0f,rho)):32.0f;\n" \
    "}\n" \
    "// Standalone MACRO3: same seed, jitter, fade and bounded 3x3 ellipsoids\n" \
    "// as MacroAnalytic.h. Base footprint only; ray cone is not raster derivatives.\n" \
    "static uint lumaGrainMix(uint x){\n" \
    "    x^=x>>16u;x*=0x7feb352du;x^=x>>15u;x*=0x846ca68bu;x^=x>>16u;return x;\n" \
    "}\n" \
    "static float lumaGrainRandom(uint seed,int2 cell,uint channel){\n" \
    "    uint h=lumaGrainMix(seed^lumaGrainMix(uint(cell.x))^\n" \
    "        lumaGrainMix(uint(cell.y)^0xa942d51bu)^lumaGrainMix(channel));\n" \
    "    return float(h>>8u)*(1.0f/16777215.0f);\n" \
    "}\n" \
    "static float lumaGrainDistance(device const Node* nodes,uint nodeCount,uint triangle,float u,float v,float baseHit,float limit,\n" \
    "                  float2 cone,float3 e1,float3 e2,float3 direction){\n" \
    "    if(triangle>=nodes[nodeCount].meta.y)return baseHit;\n" \
    "    uint at=triangle*12u;\n" \
    "    if(alphaWord(nodes,nodeCount,at)!=0xfffffffeu)return baseHit;\n" \
    "    uint profile=alphaWord(nodes,nodeCount,at+7u);\n" \
    "    uint seed=alphaWord(nodes,nodeCount,profile);\n" \
    "    float cell=alphaFloat(nodes,nodeCount,profile+1u),lo=alphaFloat(nodes,nodeCount,profile+2u),\n" \
    "          hi=alphaFloat(nodes,nodeCount,profile+3u),height=alphaFloat(nodes,nodeCount,profile+4u),\n" \
    "          aspect=alphaFloat(nodes,nodeCount,profile+5u),density=alphaFloat(nodes,nodeCount,profile+6u);\n" \
    "    float2 a=float2(alphaFloat(nodes,nodeCount,at+1u),alphaFloat(nodes,nodeCount,at+2u)),\n" \
    "         b=float2(alphaFloat(nodes,nodeCount,at+3u),alphaFloat(nodes,nodeCount,at+4u)),\n" \
    "         c=float2(alphaFloat(nodes,nodeCount,at+5u),alphaFloat(nodes,nodeCount,at+6u));\n" \
    "    float2 du=b-a,dv=c-a;\n" \
    "    float jac=du.x*dv.y-du.y*dv.x;\n" \
    "    if(abs(jac)<max(length(du)*length(dv),1e-30f)*1e-4f)return baseHit;\n" \
    "    float3 U=(e1*dv.y-e2*du.y)/jac,V=(e2*du.x-e1*dv.x)/jac;\n" \
    "    if(abs(dot(U,U)-1.0f)>0.02f||abs(dot(V,V)-1.0f)>0.02f||abs(dot(U,V))>0.02f)return baseHit;\n" \
    "    U=normalize(U);V=normalize(V-U*dot(U,V));\n" \
    "    float3 face=cross(e1,e2);float n2=dot(face,face);\n" \
    "    if(!(n2>1e-20f))return baseHit;\n" \
    "    float3 N=face/sqrt(n2);\n" \
    "    if(abs(dot(normalize(cross(U,V)),N))<0.995f)return baseHit;\n" \
    "    float3 dir=float3(dot(-direction,U),dot(-direction,V),dot(-direction,N));\n" \
    "    if(!(all(isfinite(dir)))||dir.z<0.6f||abs(dot(dir,dir)-1.0f)>1e-3f)return baseHit;\n" \
    "    float2 lattice=(a*(1.0f-u-v)+b*u+c*v)/cell;\n" \
    "    if(!(all(isfinite(lattice)))||max(abs(lattice.x),abs(lattice.y))>=1048576.0f)return baseHit;\n" \
    "    float t=clamp(baseHit/max(limit,1e-6f),0.0f,1.0f);\n" \
    "    float radius=cone.x+(cone.y-cone.x)*t;\n" \
    "    float fp=max(max((2.0f*radius/dir.z)/cell,\n" \
    "        max(abs(lattice.x),abs(lattice.y))*0.0000002384185791015625f),1e-8f);\n" \
    "    float fade=smoothstep(2.0f,8.0f,hi/cell/fp),h=height/cell*fade;\n" \
    "    if(!(h>1e-6f))return baseHit;\n" \
    "    float maxRay=(baseHit-0.001f)/cell;\n" \
    "    float2 floored=floor(lattice),frac=lattice-floored;\n" \
    "    int2 origin=int2(floored);\n" \
    "    float best=0.0f;\n" \
    "    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){\n" \
    "        int2 key=origin+int2(x,y);\n" \
    "        if(density<1.0f&&lumaGrainRandom(seed,key,0u)>=density)continue;\n" \
    "        float2 jitter=float2(0.35f)+0.3f*float2(lumaGrainRandom(seed,key,1u),lumaGrainRandom(seed,key,2u));\n" \
    "        float2 centre=float2(float(x),float(y))+jitter-frac;\n" \
    "        float ru=0.5f*(lo+(hi-lo)*lumaGrainRandom(seed,key,3u))/cell;\n" \
    "        float rv=ru*(aspect+(1.0f-aspect)*lumaGrainRandom(seed,key,4u));\n" \
    "        if(ru<=1e-6f||rv<=1e-6f)continue;\n" \
    "        float3 radii=float3(ru,rv,h),q=float3(-centre,0.0f)/radii,d=dir/radii;\n" \
    "        float aa=dot(d,d),bb=dot(q,d),cc=dot(q,q)-1.0f,disc=bb*bb-aa*cc;\n" \
    "        if(!(disc>=0.0f&&aa>0.0f))continue;\n" \
    "        float hit=(-bb+sqrt(disc))/aa;\n" \
    "        if(hit>best&&hit<maxRay)best=hit;\n" \
    "    }\n" \
    "    float corrected=baseHit-best*cell;\n" \
    "    return corrected>0.001f&&corrected<=baseHit?corrected:baseHit;\n" \
    "}\n" \
    AIVERSE_MSL_GI_BVH_RELIEF \
    AIVERSE_MSL_GI_BVH_TERRAIN \
    "static bool alphaAccept(device const Node* nodes,uint nodeCount,uint triangle,float u,float v,float hit,float limit,float2 cone,\n" \
    "                      float3 e1,float3 e2,float3 direction) {\n" \
    "    uint4 header=nodes[nodeCount].meta;\n" \
    "    if(triangle>=header.y)return false;\n" \
    "    uint at=triangle*12u;\n" \
    "    uint image=alphaWord(nodes,nodeCount,at);\n" \
    "    if(image==0xffffffffu||image==0xfffffffeu)return true;\n" \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    "    if(image==0xfffffffcu)return true;\n" \
    "#endif\n" \
    "#if defined(LUMAWEAVE_RELIEF_VISIBILITY)\n" \
    "    if(image==0xfffffffdu)return true;\n" \
    "#endif\n" \
    "    if(image>=header.z)return false;\n" \
    "    uint desc=header.y*12u+image*4u;\n" \
    "    uint levels=alphaWord(nodes,nodeCount,desc),count=alphaWord(nodes,nodeCount,desc+1u),flags=alphaWord(nodes,nodeCount,desc+2u);\n" \
    "    float2 a=float2(alphaFloat(nodes,nodeCount,at+1u),alphaFloat(nodes,nodeCount,at+2u));\n" \
    "    float2 b=float2(alphaFloat(nodes,nodeCount,at+3u),alphaFloat(nodes,nodeCount,at+4u));\n" \
    "    float2 c=float2(alphaFloat(nodes,nodeCount,at+5u),alphaFloat(nodes,nodeCount,at+6u));\n" \
    "    float2 uv=a*(1.0f-u-v)+b*u+c*v;\n" \
    "    float va=clamp(alphaFloat(nodes,nodeCount,at+7u)*(1.0f-u-v)+alphaFloat(nodes,nodeCount,at+8u)*u+\n" \
    "                    alphaFloat(nodes,nodeCount,at+9u)*v,0.0f,1.0f);\n" \
    "    float lod=0.0f;\n" \
    "    if((flags&3u)==2u&&count>1u){\n" \
    "        float2 dim=float2(float(alphaWord(nodes,nodeCount,levels)),float(alphaWord(nodes,nodeCount,levels+1u)));\n" \
    "        lod=clamp(alphaMip(e1,e2,direction,b-a,c-a,dim,hit,limit,cone),0.0f,float(count-1u));\n" \
    "    }\n" \
    "    uint low=uint(floor(lod)),high=min(low+1u,count-1u);\n" \
    "    float alpha=alphaLevel(nodes,nodeCount,levels+low*4u,uv,flags);\n" \
    "    if(high!=low)alpha=mix(alpha,alphaLevel(nodes,nodeCount,levels+high*4u,uv,flags),lod-float(low));\n" \
    "    return alpha*va*alphaFloat(nodes,nodeCount,at+10u)>=alphaFloat(nodes,nodeCount,at+11u);\n" \
    "}\n" \
    "#endif\n" \
    "struct Hit {\n" \
    "    float distance;\n" \
    "    float3 normal;\n" \
    "    float3 albedo;\n" \
    "};\n" \
    "static bool hitsBox(float3 o,float3 d,float radius,Node node) {\n" \
    "    if(any(node.lo.xyz>node.hi.xyz))return false; // empty GPU refit subtree\n" \
    "    float entry=0.0f, exit=radius;\n" \
    "    for(uint axis=0;axis<3u;++axis) {\n" \
    "        float p=o[axis],v=d[axis],mn=node.lo[axis],mx=node.hi[axis];\n" \
    "        if(abs(v)<1e-10f) {\n" \
    "            if(p<mn || p>mx)return false;\n" \
    "            continue;\n" \
    "        }\n" \
    "        float t0=(mn-p)/v,t1=(mx-p)/v;\n" \
    "        if(t0>t1) {float tmp=t0;t0=t1;t1=tmp;}\n" \
    "        entry=max(entry,t0);\n" \
    "        exit=min(exit,t1);\n" \
    "        if(entry>exit)return false;\n" \
    "    }\n" \
    "    return true;\n" \
    "}\n" \
    "static Hit traceBvh(float3 origin,float3 direction,float limit,\n" \
    "                    device const Tri* tris,device const Node* nodes,uint nodeCount\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "                    ,float2 cone\n" \
    "#endif\n" \
    "                    ) {\n" \
    "    Hit hit{limit,float3(0.0),float3(0.0)};\n" \
    "    if(nodeCount==0u)return hit;\n" \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    "    if(!lumaTerrainPacketValid(nodes,nodeCount))return hit;\n" \
    "#endif\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "    const float padding=nodes[nodeCount].lo.x;\n" \
    "#else\n" \
    "    const float padding=0.0f;\n" \
    "#endif\n" \
    "    uint stack[64];\n" \
    "    uint top=1u;\n" \
    "    stack[0]=0u;\n" \
    "    while(top!=0u) {\n" \
    "        uint nodeIndex=stack[--top];\n" \
    "        if(nodeIndex>=nodeCount)continue;\n" \
    "        Node node=nodes[nodeIndex];\n" \
    "        if(!hitsBox(origin,direction,hit.distance+padding,node))continue;\n" \
    "        uint count=node.meta.w;\n" \
    "        if(count!=0u) {\n" \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    "            uint total=nodes[nodeCount].meta.y;\n" \
    "            if(node.meta.z>total||count>total-node.meta.z)continue;\n" \
    "#endif\n" \
    "            for(uint j=node.meta.z;j<node.meta.z+count;++j) {\n" \
    "                Tri t=tris[j];\n" \
    "                float3 e1=t.b.xyz-t.a.xyz,e2=t.c.xyz-t.a.xyz;\n" \
    "                float3 crossD=cross(direction,e2);\n" \
    "                float det=dot(e1,crossD);\n" \
    "                if(abs(det)<1e-10f)continue;\n" \
    "                float inv=1.0f/det;\n" \
    "                float3 s=origin-t.a.xyz;\n" \
    "                float u=dot(s,crossD)*inv;\n" \
    "                const float edgeEpsilon=5e-7f; if(u < -edgeEpsilon || u > 1.0f+edgeEpsilon)continue;\n" \
    "                float3 q=cross(s,e1);\n" \
    "                float v=dot(direction,q)*inv;\n" \
    "                if(v < -edgeEpsilon || u+v > 1.0f+edgeEpsilon)continue;\n" \
    "                float d=dot(e2,q)*inv;\n" \
    "                if(d>0.001f && d<hit.distance+padding) {\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "                    if(!alphaAccept(nodes,nodeCount,j,u,v,d,limit,cone,e1,e2,direction))continue;\n" \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    "                    if(alphaWord(nodes,nodeCount,j*12u)==0xfffffffcu)\n" \
    "                        d=lumaTerrainDistance(nodes,nodeCount,j,u,v,d,limit,cone,t.a.xyz,e1,e2,direction);\n" \
    "                    else\n" \
    "#endif\n" \
    "#if defined(LUMAWEAVE_RELIEF_VISIBILITY)\n" \
    "                    if(alphaWord(nodes,nodeCount,j*12u)==0xfffffffdu)\n" \
    "                        d=lumaReliefDistance(nodes,nodeCount,j,u,v,d,limit,cone,e1,e2,direction);\n" \
    "                    else\n" \
    "#endif\n" \
    "                    if(padding>0.0f)d=lumaGrainDistance(nodes,nodeCount,j,u,v,d,limit,cone,e1,e2,direction);\n" \
    "#endif\n" \
    "                    if(!(d>0.001f&&d<hit.distance))continue;\n" \
    "                    hit.distance=d;\n" \
    "                    hit.normal=normalize(cross(e1,e2));\n" \
    "                    hit.albedo=t.albedo.xyz;\n" \
    "                }\n" \
    "            }\n" \
    "        } else {\n" \
    "            // Median splits cap tree depth; 64 entries far exceeds the maximum.\n" \
    "            uint children=node.meta.y==0xffffffffu?1u:2u;\n" \
    "            if(top+children<=64u) {\n" \
    "                if(children==2u)stack[top++]=node.meta.y;\n" \
    "                stack[top++]=node.meta.x;\n" \
    "            }\n" \
    "        }\n" \
    "    }\n" \
    "    return hit;\n" \
    "}\n"
#endif
