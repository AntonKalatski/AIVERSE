// Opt-in PBR-reflected direct lighting for LumaWeave's High/Ultra Metal path.
// Input material: linear baseColor.rgb, metallic.a.
// Input surface: signed world normal.rgb, perceptual roughness.a.
// Source is the same opaque ModelDraw material path (or host custom receiver).
// Output RGB is ALREADY reflected direct light (diffuse + GGX specular).
// Never multiply this output by material albedo in HDR composition again.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GiGpuBvhMetalShader.h"
#include "LumaWeaveMetalCommon.h"
#include "LumaWeaveMetalScreenCommon.h"

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
#define AIVERSE_MSL_LUMAWEAVE_PBR_REFLECTED ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_STATUS ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA_STATUS ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF_STATUS ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF ""
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF_STATUS ""
#else
#define AIVERSE_MSL_LUMAWEAVE_PBR_REFLECTED \
    "static float3 lumaPbrReflected(LumaLight l,float3 p,float3 n,float3 v,\n" \
    "                               float3 base,float metallic,float rough) {\n" \
    "    float3 cosineRadiance=directUnshadowed(l,p,n);\n" \
    "    if(all(cosineRadiance<=float3(0.0f)))return float3(0);\n" \
    "    float3 toLight=lumaLightPoint(l,p)-p;\n" \
    "    const float dist2=dot(toLight,toLight);\n" \
    "    if(dist2<=.0001f)return float3(0);\n" \
    "    float3 L=toLight*rsqrt(dist2);\n" \
    "    const float ndl=max(dot(n,L),0.0f);\n" \
    "    const float ndv=max(dot(n,v),0.0f);\n" \
    "    if(ndl<=1e-5f || ndv<=1e-5f)return float3(0);\n" \
    "    float3 halfVector=v+L;\n" \
    "    float h2=dot(halfVector,halfVector);\n" \
    "    if(h2<=1e-8f)return float3(0);\n" \
    "    float3 H=halfVector*rsqrt(h2);\n" \
    "    const float ndh=max(dot(n,H),0.0f);\n" \
    "    const float vdh=max(dot(v,H),0.0f);\n" \
    "\n" \
    "    float alpha=max(.045f,rough);\n" \
    "    // Area source: widen the lobe by its angular size and keep its energy.\n" \
    "    const float sr=lumaSourceRadius(l);\n" \
    "    const float widened=clamp(alpha+sr*rsqrt(dist2)*.5f,.045f,1.0f);\n" \
    "    const float energy=(alpha*alpha)/(widened*widened);\n" \
    "    alpha=widened;\n" \
    "    const float a=alpha*alpha;\n" \
    "    const float a2=a*a;\n" \
    "    const float d=ndh*ndh*(a2-1.0f)+1.0f;\n" \
    "    const float D=energy*a2/(3.141592653589793f*d*d);\n" \
    "    const float k=(alpha+1.0f)*(alpha+1.0f)*.125f;\n" \
    "    const float G=(ndl/(ndl*(1.0f-k)+k))*\n" \
    "                  (ndv/(ndv*(1.0f-k)+k));\n" \
    "    const float3 F0=mix(float3(.04f),base,metallic);\n" \
    "    const float3 F=F0+(1.0f-F0)*pow(max(1.0f-vdh,0.0f),5.0f);\n" \
    "    const float3 diffuse=base*(1.0f-metallic)*(1.0f-F)*\n" \
    "                         (1.0f/3.141592653589793f);\n" \
    "    const float3 specular=(D*G*F)/max(4.0f*ndl*ndv,1e-5f);\n" \
    "    return cosineRadiance*(diffuse+specular);\n" \
    "}\n" \
    "\n"

#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR \
    "\n" \
    "#include <metal_stdlib>\n" \
    "using namespace metal;\n" \
    AIVERSE_MSL_GI_BVH_RAYQUERY \
    AIVERSE_MSL_LUMAWEAVE_COMMON \
    "\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_COMMON \
    "\n" \
    AIVERSE_MSL_LUMAWEAVE_PBR_REFLECTED \
    "static bool lumaShadowVisibleAt(float3 target,float3 world,float3 N,\n" \
    "                                device const Tri* triangles,device const Node* nodes,uint nodeCount,float2 cone) {\n" \
    "    const float3 origin=world+N*.02f;\n" \
    "    const float3 ray=target-origin;\n" \
    "    const float distance=length(ray);\n" \
    "    if(distance<=.05f)return true;\n" \
    "    const float limit=distance-.03f;\n" \
    "    return !(traceBvh(origin,ray/distance,limit,triangles,nodes,nodeCount\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "                      ,cone\n" \
    "#endif\n" \
    "                      ).distance<limit);\n" \
    "}\n" \
    "static bool lumaShadowVisible(LumaLight light,float3 world,float3 N,thread uint& rng,\n" \
    "                              device const Tri* triangles,device const Node* nodes,uint nodeCount,float2 cone) {\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "    float3 target=lumaLightPoint(light,world+N*.02f);\n" \
    "#else\n" \
    "    float3 target=lumaShadowTarget(light,world+N*.02f,rng);\n" \
    "#endif\n" \
    "    return lumaShadowVisibleAt(target,world,N,triangles,nodes,nodeCount,cone);\n" \
    "}\n" \
    "kernel void cs_main(\n" \
    "    uint i [[thread_position_in_grid]],\n" \
    "    device const LumaLight* lights [[buffer(0)]],\n" \
    "    device const LumaCell* cells [[buffer(1)]],\n" \
    "    device const uint* candidates [[buffer(2)]],\n" \
    "    device const Tri* triangles [[buffer(3)]],\n" \
    "    device const Node* nodes [[buffer(4)]],\n" \
    "#if defined(LUMAWEAVE_GPU_CASTER_STATUS)\n" \
    "    device atomic_uint* casterStatus [[buffer(5)]],\n" \
    "#endif\n" \
    "    constant LumaScreenParams& p [[buffer(8)]],\n" \
    "    texture2d<float,access::write> output [[texture(0)]],\n" \
    "    depth2d<float> sceneDepth [[texture(1)]],\n" \
    "    texture2d<float> surfaceMaterial [[texture(2)]],\n" \
    "    texture2d<float> surfaceNormal [[texture(3)]],\n" \
    "    depth2d<float> receiverDepth [[texture(4)]],\n" \
    "    texture2d<float> shadowRatio [[texture(5)]]) {\n" \
    "    if(i>=p.limits.z)return;\n" \
    "    uint2 pixel=uint2(i%p.control.z,i/p.control.z);\n" \
    "#if defined(LUMAWEAVE_GPU_CASTER_STATUS)\n" \
    "    if(atomic_load_explicit(casterStatus,memory_order_relaxed)!=0x80000000u){\n" \
    "        output.write(float4(0),pixel);return;\n" \
    "    }\n" \
    "#endif\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    "    if(!lumaTerrainPacketValid(nodes,p.control.x)){\n" \
    "#elif defined(LUMAWEAVE_RELIEF_VISIBILITY)\n" \
    "    if(p.control.x==0u||nodes[p.control.x].meta.x!=0x414c5232u){\n" \
    "#else\n" \
    "    if(p.control.x==0u||nodes[p.control.x].meta.x!=0x414c5048u){\n" \
    "#endif\n" \
    "        output.write(float4(0),pixel);return;\n" \
    "    }\n" \
    "#endif\n" \
    "    const uint shadowMode=p.limits.w==0u?p.limits.y:0u;\n" \
    "    const uint2 outPixel=pixel;\n" \
    "    if(shadowMode==1u)pixel=min(pixel*2u+lumaShadowOffset(p),uint2(p.resolution.xy)-1u);\n" \
    "    const float2 uv=(float2(pixel)+.5f)/p.resolution.xy;\n" \
    "    const bool flipped=p.eye.w>.5f;\n" \
    "    const float sceneZ=depthAt(sceneDepth,uv,flipped);\n" \
    "    if(sceneZ>=.99999f || sceneZ<=0.0f) {\n" \
    "        output.write(float4(0),outPixel);return;\n" \
    "    }\n" \
    "    const float receiverZ=depthAt(receiverDepth,uv,flipped);\n" \
    "    if(receiverZ>=.99999f || abs(receiverZ-sceneZ)>.008f) {\n" \
    "        // Unknown custom surface or occluded ModelDraw: no borrowed PBR\n" \
    "        // material may be projected onto a different visible receiver.\n" \
    "        output.write(float4(0,0,0,sceneZ),outPixel);return;\n" \
    "    }\n" \
    "    const float2 readUv=flipped?float2(uv.x,1.0f-uv.y):uv;\n" \
    "    const float4 material=surfaceMaterial.sample(lumaDepthSampler,readUv);\n" \
    "    const float4 surface=surfaceNormal.sample(lumaDepthSampler,readUv);\n" \
    "    const float n2=dot(surface.xyz,surface.xyz);\n" \
    "    if(n2<.25f || !all(isfinite(surface))) {\n" \
    "        output.write(float4(0,0,0,sceneZ),outPixel);return;\n" \
    "    }\n" \
    "    const float3 N=surface.xyz*rsqrt(n2);\n" \
    "    const float3 base=clamp(material.rgb,float3(0),float3(1));\n" \
    "    const float metallic=clamp(material.a,0.0f,1.0f);\n" \
    "    const float rough=clamp(surface.w,.045f,1.0f);\n" \
    "    const float3 world=lumaWorld(uv,sceneZ,p);\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "    const float pixelRadius=.5f*max(length(lumaWorld(uv+float2(1.0f/p.resolution.x,0),sceneZ,p)-world),\n" \
    "                                    length(lumaWorld(uv+float2(0,1.0f/p.resolution.y),sceneZ,p)-world));\n" \
    "    if(!isfinite(pixelRadius)){output.write(float4(0),outPixel);return;}\n" \
    "#else\n" \
    "    const float pixelRadius=0.f;\n" \
    "#endif\n" \
    "    float3 V=p.eye.xyz-world;\n" \
    "    const float v2=dot(V,V);\n" \
    "    if(v2<1e-8f) {\n" \
    "        output.write(float4(0,0,0,sceneZ),outPixel);return;\n" \
    "    }\n" \
    "    V*=rsqrt(v2);\n" \
    "\n" \
    "    const float3 grid=(world-p.origin.xyz)/p.cellSize.xyz;\n" \
    "    const int3 cell=int3(floor(grid));\n" \
    "    bool full=any(cell<int3(0)) || any(cell>=int3(p.dims.xyz));\n" \
    "    LumaCell entry{0,0,0,0};\n" \
    "    // Bounded grid (cellSize.w = 1) encloses every source: none outside it.\n" \
    "    if(full && p.cellSize.w>.5f)full=false;\n" \
    "    else if(!full) {\n" \
    "        uint id=uint(cell.x)+p.dims.x*(uint(cell.y)+p.dims.y*uint(cell.z));\n" \
    "        entry=cells[id];\n" \
    "        full=(entry.flags&1u)!=0u;\n" \
    "    }\n" \
    "    const uint count=full?p.limits.x:entry.count;\n" \
    "    if(p.limits.w==0u) {\n" \
    "        // Exact estimator (samples = 0): every candidate, own shadow ray (area sources: jittered target).\n" \
    "        uint shadowRng=(i+1u)*2654435761u ^ (p.control.y+1u)*2246822519u;\n" \
    "        if(!shadowRng)shadowRng=1u;\n" \
    "        const float eyeDistance=sqrt(v2);\n" \
    "        if(shadowMode==1u) {\n" \
    "            // Area-light points: an R2 sequence over frames, offset per pixel (white noise in space,\n" \
    "            // even coverage in time), averaged by the reprojected history below and the full pass's filter.\n" \
    "            uint pixelHash=(outPixel.x*73856093u)^(outPixel.y*19349663u)^0x9e3779b9u;\n" \
    "            if(!pixelHash)pixelHash=1u;\n" \
    "            const float3 offset=float3(float(nextRandom(pixelHash)),float(nextRandom(pixelHash)),\n" \
    "                                       float(nextRandom(pixelHash)))*(1.0f/4294967296.0f);\n" \
    "            const uint frame=p.control.y&1023u;\n" \
    "            float lit=0.0f,total=0.0f;\n" \
    "            for(uint j=0;j<count;++j) {\n" \
    "                const uint id=full?j:candidates[entry.first+j];\n" \
    "                if(id>=p.limits.x)continue;\n" \
    "                const LumaLight light=lights[id];\n" \
    "                if(!(light.settings.z>.5f))continue;\n" \
    "                const float w=importance(lumaPbrReflected(light,world,N,V,base,metallic,rough),1.0f);\n" \
    "                if(!(w>0.0f))continue;\n" \
    "                total+=w;\n" \
    "                const float3 u=fract(offset+lumaR2(frame+id*7u));\n" \
    "                if(lumaShadowVisibleAt(lumaShadowTargetU(light,world+N*.02f,u),world,N,triangles,nodes,p.control.x,float2(pixelRadius,lumaSourceRadius(light))))lit+=w;\n" \
    "            }\n" \
    "            float ratio=total>0.0f?lit/total:-1.0f;\n" \
    "            if(ratio>=0.0f && p.prevEye.w>.5f) {   // reprojected history at the same surface point\n" \
    "                const float4 c=p.prevVP*float4(world,1.0f);\n" \
    "                if(c.w>1e-5f) {\n" \
    "                    const float2 puv=c.xy/c.w*.5f+.5f;\n" \
    "                    if(all(puv>float2(0)) && all(puv<float2(1))) {\n" \
    "                        const uint2 size=uint2(shadowRatio.get_width(),shadowRatio.get_height());\n" \
    "                        const float4 h=shadowRatio.read(min(uint2(puv*p.resolution.xy*.5f),size-1u));\n" \
    "                        const float expected=length(world-p.prevEye.xyz);\n" \
    "                        if(h.x>=0.0f && abs(h.y-expected)<.02f*expected+.02f)ratio=mix(h.x,ratio,.15f);\n" \
    "                    }\n" \
    "                }\n" \
    "            }\n" \
    "            output.write(float4(ratio,eyeDistance,0,0),outPixel);\n" \
    "            return;\n" \
    "        }\n" \
    "        const bool split=shadowMode==2u;\n" \
    "        float3 exact=float3(0),shadowed=float3(0);\n" \
    "        for(uint j=0;j<count;++j) {\n" \
    "            const uint id=full?j:candidates[entry.first+j];\n" \
    "            if(id>=p.limits.x)continue;\n" \
    "            const LumaLight light=lights[id];\n" \
    "            const float3 rgb=lumaPbrReflected(light,world,N,V,base,metallic,rough);\n" \
    "            if(!(max(rgb.r,max(rgb.g,rgb.b))>0.0f))continue;\n" \
    "            if(light.settings.z>.5f && p.control.x!=0u) {\n" \
    "                if(split){shadowed+=rgb;continue;}\n" \
    "                if(!lumaShadowVisible(light,world,N,shadowRng,triangles,nodes,p.control.x,float2(pixelRadius,lumaSourceRadius(light))))continue;\n" \
    "            }\n" \
    "            exact+=rgb;\n" \
    "        }\n" \
    "        if(split && max(shadowed.r,max(shadowed.g,shadowed.b))>0.0f) {\n" \
    "            const float ratio=lumaShadowRatio(shadowRatio,pixel,eyeDistance,p);\n" \
    "            if(ratio>=0.0f) exact+=shadowed*ratio;\n" \
    "            else for(uint j=0;j<count;++j) {   // no agreeing neighbour: own rays\n" \
    "                const uint id=full?j:candidates[entry.first+j];\n" \
    "                if(id>=p.limits.x)continue;\n" \
    "                const LumaLight light=lights[id];\n" \
    "                if(!(light.settings.z>.5f))continue;\n" \
    "                const float3 rgb=lumaPbrReflected(light,world,N,V,base,metallic,rough);\n" \
    "                if(!(max(rgb.r,max(rgb.g,rgb.b))>0.0f))continue;\n" \
    "                if(lumaShadowVisible(light,world,N,shadowRng,triangles,nodes,p.control.x,float2(pixelRadius,lumaSourceRadius(light))))exact+=rgb;\n" \
    "            }\n" \
    "        }\n" \
    "        output.write(float4(clamp(exact,float3(0),float3(65504)),sceneZ),outPixel);\n" \
    "        return;\n" \
    "    }\n" \
    "    float totalWeight=0.0f;\n" \
    "    for(uint j=0;j<count;++j) {\n" \
    "        uint id=full?j:candidates[entry.first+j];\n" \
    "        if(id>=p.limits.x)continue;\n" \
    "        const LumaLight l=lights[id];\n" \
    "        totalWeight+=importance(lumaPbrReflected(l,world,N,V,base,metallic,rough),\n" \
    "                                l.settings.y);\n" \
    "    }\n" \
    "    if(!(totalWeight>0.0f) || !isfinite(totalWeight)) {\n" \
    "        output.write(float4(0,0,0,sceneZ),outPixel);return;\n" \
    "    }\n" \
    "\n" \
    "    uint rng=(i+1u)*747796405u ^ (p.control.y+1u)*2891336453u;\n" \
    "    if(!rng)rng=1u;\n" \
    "    float3 direct=float3(0);\n" \
    "    for(uint sample=0;sample<p.limits.w;++sample) {\n" \
    "        const float threshold=float(nextRandom(rng))*\n" \
    "                              (1.0f/4294967296.0f)*totalWeight;\n" \
    "        float cumulative=0.0f;\n" \
    "        float selectedWeight=0.0f;\n" \
    "        float3 contribution=float3(0);\n" \
    "        LumaLight selected=lights[0];\n" \
    "        for(uint j=0;j<count;++j) {\n" \
    "            const uint id=full?j:candidates[entry.first+j];\n" \
    "            if(id>=p.limits.x)continue;\n" \
    "            const LumaLight light=lights[id];\n" \
    "            const float3 rgb=lumaPbrReflected(light,world,N,V,base,metallic,rough);\n" \
    "            const float weight=importance(rgb,light.settings.y);\n" \
    "            if(weight<=0.0f)continue;\n" \
    "            cumulative+=weight;\n" \
    "            if(threshold<cumulative || j==count-1u) {\n" \
    "                contribution=rgb;\n" \
    "                selectedWeight=weight;\n" \
    "                selected=light;\n" \
    "                break;\n" \
    "            }\n" \
    "        }\n" \
    "        if(selectedWeight<=0.0f)continue;\n" \
    "        bool occluded=false;\n" \
    "        if(selected.settings.z>.5f && p.control.x!=0u) {\n" \
    "            const float3 origin=world+N*.02f;\n" \
    "            const float3 ray=lumaShadowTarget(selected,origin,rng)-origin;\n" \
    "            const float distance=length(ray);\n" \
    "            if(distance>.05f) {\n" \
    "                const float limit=distance-.03f;\n" \
    "                occluded=traceBvh(origin,ray/distance,limit,triangles,\n" \
    "                                  nodes,p.control.x\n" \
    "#if defined(LUMAWEAVE_ALPHA_VISIBILITY)\n" \
    "                                  ,float2(pixelRadius,lumaSourceRadius(selected))\n" \
    "#endif\n" \
    "                                  ).distance<limit;\n" \
    "            }\n" \
    "        }\n" \
    "        if(!occluded)direct+=contribution*(totalWeight/selectedWeight);\n" \
    "    }\n" \
    "    direct/=max(float(p.limits.w),1.0f);\n" \
    "    direct=clamp(direct,float3(0),float3(65504));\n" \
    "    output.write(float4(direct,sceneZ),outPixel);\n" \
    "}\n"

// GPU-produced caster packets are admitted only through this explicit variant.
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_STATUS \
    "\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR

#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA \
    "\n#define LUMAWEAVE_ALPHA_VISIBILITY 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR

#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA_STATUS \
    "\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA

// Distinct ALR2 consumers. Status-gated refit reads the same existing
// Metal atomic status before the ALR2 header at the logical node count.
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF \
    "\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_ALPHA

#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF_STATUS \
    "\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF

// Distinct staged ALR3 Metal PBR consumers; no current host admits them.
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF \
    "\n#define LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF
#define AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF_STATUS \
    "\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n" \
    AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF
#endif
