#pragma once
// Exact integer texel gathers from host-owned depth-tested tile attachments.
namespace aiverse::render::macro {
// WebGL has neither native compute backend. Keep non-null source interfaces.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kTileCaptureMetal="";
inline constexpr const char* kTileCaptureVulkan="";
#else
inline constexpr const char* kTileCaptureMetal=R"MSL(#include <metal_stdlib>
using namespace metal;
struct ResolveSample {
    float4 baseColor,candidateColor,depths;
    uint4 owners,sites;
};
struct CaptureParams { uint4 viewport; uint4 tile; };
bool captureColor(float4 c) {
    return all(isfinite(c))&&min(c.x,min(c.y,c.z))>=0.0&&
        max(c.x,max(c.y,c.z))<=65504.0&&c.w>=0.0&&c.w<=1.0;
}
bool captureDepth(float d){return isfinite(d)&&d>=0.0&&d<=1.0;}
bool captureOwner(float4 m,thread uint& owner){
    if(!isfinite(m.y)||!isfinite(m.z)||m.y<0.0||m.y>65535.0||
       m.z<0.0||m.z>65535.0||floor(m.y)!=m.y||floor(m.z)!=m.z)return false;
    owner=uint(m.y)|(uint(m.z)<<16u);return true;
}
ResolveSample captureSample(CaptureParams p,uint id,texture2d<float,access::read> baseColor,texture2d<float,access::read> baseMeta,texture2d<float,access::read> candColor,texture2d<float,access::read> candMeta) {
    ResolveSample q;
    q.baseColor=float4(0.0);q.candidateColor=float4(0.0);q.depths=float4(0.0);
    q.owners=uint4(0u);q.sites=uint4(0u);
    uint rate=p.tile.z,lanes=rate*rate,pixel=id/lanes,lane=id%lanes;
    uint lx=(pixel%p.tile.x)*rate+lane%rate;
    uint ly=(pixel/p.tile.x)*rate+lane/rate;
    uint sy=p.tile.w!=0u?ly:p.tile.y*rate-1u-ly;
    uint2 coord=uint2(lx,sy);
    uint site=(p.viewport.w*rate+ly)*(p.viewport.x*rate)+p.viewport.z*rate+lx;
    float4 bc=baseColor.read(coord), bm=baseMeta.read(coord);
    uint owner=0u;
    if((bm.w!=1.0&&bm.w!=2.0)||!captureOwner(bm,owner)||
       !captureDepth(bm.x)||!captureColor(bc)||(owner==0u&&(bm.w!=1.0||bm.x!=1.0)))return q;
    q.baseColor=bc;q.depths.x=bm.x;q.depths.z=1.0;
    q.owners.x=owner;q.sites.x=site;q.sites.z=2u|(bm.w==2.0?1u:0u);
    float4 cc=candColor.read(coord),cm=candMeta.read(coord);
    uint candidate=0u;
    if(cm.w==1.0&&captureOwner(cm,candidate)&&candidate!=0u&&captureDepth(cm.x)&&captureColor(cc)){
        q.candidateColor=cc;q.depths.y=cm.x;q.depths.w=1.0;
        q.owners.z=candidate;q.sites.y=site;
    }
    return q;
}

kernel void cs_main(device ResolveSample* samples [[buffer(0)]],
                    constant CaptureParams& p [[buffer(8)]],
                    texture2d<float,access::read> baseColor [[texture(0)]],
                    texture2d<float,access::read> baseMeta [[texture(1)]],
                    texture2d<float,access::read> candColor [[texture(2)]],
                    texture2d<float,access::read> candMeta [[texture(3)]],
                    uint id [[thread_position_in_grid]]) {
    uint count=p.tile.x*p.tile.y*p.tile.z*p.tile.z;
    if(id>=count)return;
    samples[id]=captureSample(p,id,baseColor,baseMeta,candColor,candMeta);
}
)MSL";
// TextureResources compute body: the Vulkan backend prepends #version 450
// (VkCompute.cpp contract). A second #version fails glslang on every device.
inline constexpr const char* kTileCaptureVulkan=R"GLSL(
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
layout(set=0,binding=4) uniform sampler2D baseColor;
layout(set=0,binding=5) uniform sampler2D baseMeta;
layout(set=0,binding=6) uniform sampler2D candColor;
layout(set=0,binding=7) uniform sampler2D candMeta;
struct ResolveSample {
    vec4 baseColor,candidateColor,depths;
    uvec4 owners,sites;
};
struct CaptureParams { uvec4 viewport; uvec4 tile; };
bool captureColor(vec4 c) {
    return !any(isnan(c))&&!any(isinf(c))&&min(c.x,min(c.y,c.z))>=0.0&&
        max(c.x,max(c.y,c.z))<=65504.0&&c.w>=0.0&&c.w<=1.0;
}
bool captureDepth(float d){return (!isnan(d)&&!isinf(d))&&d>=0.0&&d<=1.0;}
bool captureOwner(vec4 m,out uint owner){
    if(!(!isnan(m.y)&&!isinf(m.y))||!(!isnan(m.z)&&!isinf(m.z))||m.y<0.0||m.y>65535.0||
       m.z<0.0||m.z>65535.0||floor(m.y)!=m.y||floor(m.z)!=m.z)return false;
    owner=uint(m.y)|(uint(m.z)<<16u);return true;
}
ResolveSample captureSample(CaptureParams p,uint id) {
    ResolveSample q;
    q.baseColor=vec4(0.0);q.candidateColor=vec4(0.0);q.depths=vec4(0.0);
    q.owners=uvec4(0u);q.sites=uvec4(0u);
    uint rate=p.tile.z,lanes=rate*rate,pixel=id/lanes,lane=id%lanes;
    uint lx=(pixel%p.tile.x)*rate+lane%rate;
    uint ly=(pixel/p.tile.x)*rate+lane/rate;
    uint sy=p.tile.w!=0u?ly:p.tile.y*rate-1u-ly;
    uvec2 coord=uvec2(lx,sy);
    uint site=(p.viewport.w*rate+ly)*(p.viewport.x*rate)+p.viewport.z*rate+lx;
    vec4 bc=texelFetch(baseColor,ivec2(coord),0), bm=texelFetch(baseMeta,ivec2(coord),0);
    uint owner=0u;
    if((bm.w!=1.0&&bm.w!=2.0)||!captureOwner(bm,owner)||
       !captureDepth(bm.x)||!captureColor(bc)||(owner==0u&&(bm.w!=1.0||bm.x!=1.0)))return q;
    q.baseColor=bc;q.depths.x=bm.x;q.depths.z=1.0;
    q.owners.x=owner;q.sites.x=site;q.sites.z=2u|(bm.w==2.0?1u:0u);
    vec4 cc=texelFetch(candColor,ivec2(coord),0),cm=texelFetch(candMeta,ivec2(coord),0);
    uint candidate=0u;
    if(cm.w==1.0&&captureOwner(cm,candidate)&&candidate!=0u&&captureDepth(cm.x)&&captureColor(cc)){
        q.candidateColor=cc;q.depths.y=cm.x;q.depths.w=1.0;
        q.owners.z=candidate;q.sites.y=site;
    }
    return q;
}

layout(std430,set=0,binding=12) writeonly buffer CaptureOutput { ResolveSample data[]; } samples;
layout(std140,set=0,binding=16) uniform CaptureBlock { CaptureParams p; } args;
void main(){
    uint id=gl_GlobalInvocationID.x;
    uint count=args.p.tile.x*args.p.tile.y*args.p.tile.z*args.p.tile.z;
    if(id>=count)return;
    samples.data[id]=captureSample(args.p,id);
}
)GLSL";
#endif
} // namespace aiverse::render::macro
