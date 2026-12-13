#pragma once
// Keep the admission predicate in sync with MacroTileComposition.h.
// A skipped lane performs NO store, preserving the existing HDR target.
namespace aiverse::render::macro {
// WebGL has neither native compute backend. Keep non-null source interfaces.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kTileCompositeMetal="";
inline constexpr const char* kTileCompositeVulkan="";
#else
inline constexpr const char* kTileCompositeMetal=R"MSL(#include <metal_stdlib>
using namespace metal;
struct Sample { float4 baseColor,candidateColor,depths; uint4 owners,sites; };
struct Pixel { float4 color,depthRange; uint4 masks; };
struct Params { uint4 viewport; uint4 tile; };
bool validColor(float4 c) {
    return all(isfinite(c))&&min(c.x,min(c.y,c.z))>=0.f&&
        max(c.x,max(c.y,c.z))<=65504.f&&c.w>=0.f&&c.w<=1.f;
}
bool validDepth(float d){return isfinite(d)&&d>=0.f&&d<=1.f;}
bool matchesNativeDepth(float replay,float actual) {
    if(!validDepth(replay)||!validDepth(actual)||replay>=1.f||actual>=1.f)return false;
    uint a=as_type<uint>(replay==0.f?0.f:replay),b=as_type<uint>(actual==0.f?0.f:actual);
    return (a>b?a-b:b-a)<=4u;
}
bool selectPixel(Pixel r,Sample s,float4 m,float actualDepth,uint lanes,uint site){
    uint full=(1u<<lanes)-1u;
    if(r.masks.w!=lanes||r.masks.y!=full||r.masks.x==0u||
       (r.masks.x&~full)!=0u||(r.masks.z&5u)!=5u||
       (r.masks.z&~7u)!=0u||!validColor(r.color))return false;
    if(s.depths.z!=1.f||!validColor(s.baseColor)||!validDepth(s.depths.x)||
       (s.sites.z&2u)==0u||(s.sites.z&~3u)!=0u||s.sites.w!=0u||
       s.sites.x!=site||s.owners.x==0u||s.owners.y!=0u)return false;
    if(m.w!=2.f||!matchesNativeDepth(m.x,actualDepth)||!isfinite(m.y)||!isfinite(m.z)||
       m.y<0.f||m.y>65535.f||m.z<0.f||m.z>65535.f||
       floor(m.y)!=m.y||floor(m.z)!=m.z)return false;
    return (uint(m.y)|(uint(m.z)<<16u))==s.owners.x;
}
kernel void cs_main(device const Sample* samples [[buffer(0)]],
                    device const Pixel* pixels [[buffer(1)]],
                    constant Params& p [[buffer(8)]],
                    texture2d<float,access::write> scene [[texture(0)]],
                    texture2d<float,access::read> nativeMeta [[texture(4)]],
                    depth2d<float> nativeDepth [[texture(5)]],
                    uint id [[thread_position_in_grid]]) {
    uint w=p.viewport.x,h=p.viewport.y,rate=p.tile.z;
    if(w==0u||h==0u||w>16384u||h>16384u||(rate!=2u&&rate!=4u)||
       p.tile.x==0u||p.tile.x>32u||p.tile.y==0u||p.tile.y>32u||
       p.viewport.z>=w||p.viewport.w>=h||p.tile.x>w-p.viewport.z||
       p.tile.y>h-p.viewport.w||p.tile.w>7u||id>=p.tile.x*p.tile.y||
       scene.get_width()!=w||scene.get_height()!=h||
       nativeDepth.get_width()!=w||nativeDepth.get_height()!=h||
       nativeMeta.get_width()!=((p.tile.w&2u)!=0u?p.tile.x:w)||
       nativeMeta.get_height()!=((p.tile.w&2u)!=0u?p.tile.y:h))return;
    uint x=p.viewport.z+id%p.tile.x,y=p.viewport.w+id/p.tile.x;
    uint2 coord=uint2(x,(p.tile.w&1u)!=0u?y:h-1u-y);
    uint2 metaCoord=coord;
    if((p.tile.w&2u)!=0u){
        uint ly=id/p.tile.x;
        metaCoord=uint2(id%p.tile.x,(p.tile.w&4u)!=0u?ly:p.tile.y-1u-ly);
    }
    uint lanes=rate*rate,site=(y*rate)*(w*rate)+x*rate;
    Pixel r=pixels[id];
    if(selectPixel(r,samples[id*lanes],nativeMeta.read(metaCoord),nativeDepth.read(coord),lanes,site))
        scene.write(r.color,coord);
}
)MSL";
// TextureResources compute body: the Vulkan backend prepends #version 450
// (VkCompute.cpp contract). A second #version fails glslang on every device.
inline constexpr const char* kTileCompositeVulkan=R"GLSL(
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
layout(rgba16f,set=0,binding=0) uniform writeonly image2D scene;
layout(set=0,binding=4) uniform sampler2D nativeMeta;
layout(set=0,binding=5) uniform sampler2D nativeDepth;
struct Sample { vec4 baseColor,candidateColor,depths; uvec4 owners,sites; };
struct Pixel { vec4 color,depthRange; uvec4 masks; };
struct Params { uvec4 viewport; uvec4 tile; };
layout(std430,set=0,binding=12) readonly buffer SampleRecords {Sample data[];} samples;
layout(std430,set=0,binding=13) readonly buffer PixelRecords {Pixel data[];} pixels;
layout(std140,set=0,binding=16) uniform ParameterBlock {Params p;} args;
bool finite1(float f){return !isnan(f)&&!isinf(f);}
bool validColor(vec4 c) {
    return !any(isnan(c))&&!any(isinf(c))&&min(c.x,min(c.y,c.z))>=0.0&&
        max(c.x,max(c.y,c.z))<=65504.0&&c.w>=0.0&&c.w<=1.0;
}
bool validDepth(float d){return finite1(d)&&d>=0.0&&d<=1.0;}
bool matchesNativeDepth(float replay,float actual) {
    if(!validDepth(replay)||!validDepth(actual)||replay>=1.0||actual>=1.0)return false;
    uint a=floatBitsToUint(replay==0.0?0.0:replay),b=floatBitsToUint(actual==0.0?0.0:actual);
    return (a>b?a-b:b-a)<=4u;
}
bool selectPixel(Pixel r,Sample s,vec4 m,float actualDepth,uint lanes,uint site){
    uint full=(1u<<lanes)-1u;
    if(r.masks.w!=lanes||r.masks.y!=full||r.masks.x==0u||
       (r.masks.x&~full)!=0u||(r.masks.z&5u)!=5u||
       (r.masks.z&~7u)!=0u||!validColor(r.color))return false;
    if(s.depths.z!=1.0||!validColor(s.baseColor)||!validDepth(s.depths.x)||
       (s.sites.z&2u)==0u||(s.sites.z&~3u)!=0u||s.sites.w!=0u||
       s.sites.x!=site||s.owners.x==0u||s.owners.y!=0u)return false;
    if(m.w!=2.0||!matchesNativeDepth(m.x,actualDepth)||!finite1(m.y)||!finite1(m.z)||
       m.y<0.0||m.y>65535.0||m.z<0.0||m.z>65535.0||
       floor(m.y)!=m.y||floor(m.z)!=m.z)return false;
    return (uint(m.y)|(uint(m.z)<<16u))==s.owners.x;
}
void main() {
    Params p=args.p;
    uint id=gl_GlobalInvocationID.x,w=p.viewport.x,h=p.viewport.y,rate=p.tile.z;
    if(w==0u||h==0u||w>16384u||h>16384u||(rate!=2u&&rate!=4u)||
       p.tile.x==0u||p.tile.x>32u||p.tile.y==0u||p.tile.y>32u||
       p.viewport.z>=w||p.viewport.w>=h||p.tile.x>w-p.viewport.z||
       p.tile.y>h-p.viewport.w||p.tile.w>7u||id>=p.tile.x*p.tile.y||
       any(notEqual(imageSize(scene),ivec2(w,h)))||
       any(notEqual(textureSize(nativeDepth,0),ivec2(w,h)))||
       any(notEqual(textureSize(nativeMeta,0),(p.tile.w&2u)!=0u?ivec2(p.tile.xy):ivec2(w,h))))return;
    uint x=p.viewport.z+id%p.tile.x,y=p.viewport.w+id/p.tile.x;
    ivec2 coord=ivec2(x,(p.tile.w&1u)!=0u?y:h-1u-y);
    ivec2 metaCoord=coord;
    if((p.tile.w&2u)!=0u){
        uint ly=id/p.tile.x;
        metaCoord=ivec2(id%p.tile.x,(p.tile.w&4u)!=0u?ly:p.tile.y-1u-ly);
    }
    uint lanes=rate*rate,site=(y*rate)*(w*rate)+x*rate;
    Pixel r=pixels.data[id];
    if(selectPixel(r,samples.data[id*lanes],texelFetch(nativeMeta,metaCoord,0),texelFetch(nativeDepth,coord,0).r,lanes,site))
        imageStore(scene,coord,r.color);
}
)GLSL";
#endif
} // namespace aiverse::render::macro
