#pragma once
// Compute resolve uses the same fixed ABI and admission as MacroScreenResolve.h.
namespace aiverse::render::macro {
// WebGL has neither native compute backend. Keep non-null source interfaces.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kScreenResolveMetal="";
inline constexpr const char* kScreenResolveVulkan="";
#else
inline constexpr const char* kScreenResolveMetal=R"MSL(#include <metal_stdlib>
using namespace metal;
struct ResolveSample {
    float4 baseColor,candidateColor,depths;
    uint4 owners,sites;
};
struct ResolvedPixel {
    float4 color,depthRange;
    uint4 masks;
};
struct ResolveParams {
    uint pixelCount,samplesPerPixel,firstPixel,viewportWidth;
    uint rowPixels,viewportHeight,reserved0,reserved1;
};

bool resolveColorValid(float4 c) {
    return all(isfinite(c))&&
        min(c.x,min(c.y,c.z))>=0.0f&&max(c.x,max(c.y,c.z))<=65504.0f&&
        c.w>=0.0f&&c.w<=1.0f;
}
bool resolveDepthValid(float d) {return isfinite(d)&&d>=0.0f&&d<=1.0f;}
ResolvedPixel invalidResolvedPixel() {
    ResolvedPixel q;
    q.color=float4(0.0f);q.depthRange=float4(0.0f);q.masks=uint4(0u);
    return q;
}
ResolvedPixel resolvePixel(device const ResolveSample* samples,uint pixel,ResolveParams p) {
    ResolvedPixel q=invalidResolvedPixel();
    uint count=p.samplesPerPixel;
    if((count!=1u&&count!=4u&&count!=16u)||p.viewportWidth==0u||
       p.viewportWidth>16384u||p.viewportHeight==0u||p.viewportHeight>16384u||
       p.reserved0!=0u||p.reserved1!=0u||p.pixelCount==0u||p.pixelCount>65536u/count)return q;
    uint rate=count==16u?4u:(count==4u?2u:1u);
    uint extent=p.viewportWidth*p.viewportHeight;
    if(p.firstPixel>=extent)return q;
    uint px=p.firstPixel+pixel;
    if(p.rowPixels!=0u){
        if(p.rowPixels>32u||p.pixelCount%p.rowPixels!=0u||
           p.firstPixel%p.viewportWidth+p.rowPixels>p.viewportWidth||
           p.firstPixel/p.viewportWidth+p.pixelCount/p.rowPixels>p.viewportHeight)return q;
        px=p.firstPixel+(pixel/p.rowPixels)*p.viewportWidth+pixel%p.rowPixels;
    }else if(p.pixelCount>extent-p.firstPixel)return q;
    uint base=pixel*count;
    float weight=1.0f/float(count),nearest=1.0f,farthest=0.0f;
    uint flags=5u; // complete + uniform owner
    uint2 firstOwner=samples[base].owners.xy;
    for(uint i=0u;i<count;++i){
        ResolveSample s=samples[base+i];
        uint x=(px%p.viewportWidth)*rate+i%rate;
        uint y=(px/p.viewportWidth)*rate+i/rate;
        uint expected=y*(p.viewportWidth*rate)+x;
        bool covered=s.owners.x!=0u||s.owners.y!=0u;
        if((s.sites.z&2u)==0u||(s.sites.z&~3u)!=0u||s.sites.w!=0u||
           s.sites.x!=expected||(!covered&&(s.sites.z&1u)!=0u))return invalidResolvedPixel();
        if(s.depths.z!=1.0f||!resolveColorValid(s.baseColor)||
           !resolveDepthValid(s.depths.x)||(!covered&&s.depths.x!=1.0f))return invalidResolvedPixel();
        bool selected=covered&&(s.sites.z&1u)!=0u&&s.sites.y==expected&&
            s.owners.x==s.owners.z&&s.owners.y==s.owners.w&&
            s.depths.w==1.0f&&resolveColorValid(s.candidateColor)&&
            resolveDepthValid(s.depths.y)&&s.depths.y<=s.depths.x;
        if(selected){q.masks.x|=1u<<i;q.depthRange.w+=weight;}
        if(covered){q.masks.y|=1u<<i;q.depthRange.z+=weight;}
        if(s.owners.x!=firstOwner.x||s.owners.y!=firstOwner.y)flags&=~4u;
        q.color+=(selected?s.candidateColor:s.baseColor)*weight;
        float depth=selected?s.depths.y:s.depths.x;
        nearest=min(nearest,depth);farthest=max(farthest,depth);
    }
    if(nearest==farthest)flags|=2u;
    q.depthRange.x=nearest;q.depthRange.y=farthest;
    q.masks.z=flags;q.masks.w=count;
    return q;
}
kernel void cs_main(device const ResolveSample* samples [[buffer(0)]],
                    device ResolvedPixel* pixels [[buffer(1)]],
                    constant ResolveParams& p [[buffer(8)]],
                    uint id [[thread_position_in_grid]]) {
    if(id>=p.pixelCount)return;
    pixels[id]=resolvePixel(samples,id,p);
}
)MSL";
inline constexpr const char* kScreenResolveVulkan=R"GLSL(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
struct ResolveSample {
    vec4 baseColor,candidateColor,depths;
    uvec4 owners,sites;
};
struct ResolvedPixel {
    vec4 color,depthRange;
    uvec4 masks;
};
struct ResolveParams {
    uint pixelCount,samplesPerPixel,firstPixel,viewportWidth;
    uint rowPixels,viewportHeight,reserved0,reserved1;
};
layout(std430,set=0,binding=0) readonly buffer SampleRecords {ResolveSample data[];} samples;
layout(std430,set=0,binding=1) writeonly buffer PixelRecords {ResolvedPixel data[];} pixels;
layout(push_constant) uniform ParameterBlock {ResolveParams p;} args;

bool resolveColorValid(vec4 c) {
    return !any(isnan(c))&&!any(isinf(c))&&
        min(c.x,min(c.y,c.z))>=0.0&&max(c.x,max(c.y,c.z))<=65504.0&&
        c.w>=0.0&&c.w<=1.0;
}
bool resolveDepthValid(float d) {return !isnan(d)&&!isinf(d)&&d>=0.0&&d<=1.0;}
ResolvedPixel invalidResolvedPixel() {
    ResolvedPixel q;
    q.color=vec4(0.0);q.depthRange=vec4(0.0);q.masks=uvec4(0u);
    return q;
}
ResolvedPixel resolvePixel(uint pixel,ResolveParams p) {
    ResolvedPixel q=invalidResolvedPixel();
    uint count=p.samplesPerPixel;
    if((count!=1u&&count!=4u&&count!=16u)||p.viewportWidth==0u||
       p.viewportWidth>16384u||p.viewportHeight==0u||p.viewportHeight>16384u||
       p.reserved0!=0u||p.reserved1!=0u||p.pixelCount==0u||p.pixelCount>65536u/count)return q;
    uint rate=count==16u?4u:(count==4u?2u:1u);
    uint extent=p.viewportWidth*p.viewportHeight;
    if(p.firstPixel>=extent)return q;
    uint px=p.firstPixel+pixel;
    if(p.rowPixels!=0u){
        if(p.rowPixels>32u||p.pixelCount%p.rowPixels!=0u||
           p.firstPixel%p.viewportWidth+p.rowPixels>p.viewportWidth||
           p.firstPixel/p.viewportWidth+p.pixelCount/p.rowPixels>p.viewportHeight)return q;
        px=p.firstPixel+(pixel/p.rowPixels)*p.viewportWidth+pixel%p.rowPixels;
    }else if(p.pixelCount>extent-p.firstPixel)return q;
    uint base=pixel*count;
    float weight=1.0/float(count),nearest=1.0,farthest=0.0;
    uint flags=5u; // complete + uniform owner
    uvec2 firstOwner=samples.data[base].owners.xy;
    for(uint i=0u;i<count;++i){
        ResolveSample s=samples.data[base+i];
        uint x=(px%p.viewportWidth)*rate+i%rate;
        uint y=(px/p.viewportWidth)*rate+i/rate;
        uint expected=y*(p.viewportWidth*rate)+x;
        bool covered=s.owners.x!=0u||s.owners.y!=0u;
        if((s.sites.z&2u)==0u||(s.sites.z&~3u)!=0u||s.sites.w!=0u||
           s.sites.x!=expected||(!covered&&(s.sites.z&1u)!=0u))return invalidResolvedPixel();
        if(s.depths.z!=1.0||!resolveColorValid(s.baseColor)||
           !resolveDepthValid(s.depths.x)||(!covered&&s.depths.x!=1.0))return invalidResolvedPixel();
        bool selected=covered&&(s.sites.z&1u)!=0u&&s.sites.y==expected&&
            s.owners.x==s.owners.z&&s.owners.y==s.owners.w&&
            s.depths.w==1.0&&resolveColorValid(s.candidateColor)&&
            resolveDepthValid(s.depths.y)&&s.depths.y<=s.depths.x;
        if(selected){q.masks.x|=1u<<i;q.depthRange.w+=weight;}
        if(covered){q.masks.y|=1u<<i;q.depthRange.z+=weight;}
        if(s.owners.x!=firstOwner.x||s.owners.y!=firstOwner.y)flags&=~4u;
        q.color+=(selected?s.candidateColor:s.baseColor)*weight;
        float depth=selected?s.depths.y:s.depths.x;
        nearest=min(nearest,depth);farthest=max(farthest,depth);
    }
    if(nearest==farthest)flags|=2u;
    q.depthRange.x=nearest;q.depthRange.y=farthest;
    q.masks.z=flags;q.masks.w=count;
    return q;
}
void main(){
    uint id=gl_GlobalInvocationID.x;
    if(id>=args.p.pixelCount)return;
    pixels.data[id]=resolvePixel(id,args.p);
}
)GLSL";
#endif
} // namespace aiverse::render::macro
