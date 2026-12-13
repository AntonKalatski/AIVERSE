#pragma once
// Read native HDR in a separate compute encoder BEFORE the guarded
// storage-image write. Copy to a separate local result buffer; the raw
// resolve is immutable. No read/write alias and no previous-frame colour.
namespace aiverse::render::macro {
// WebGL has neither native compute backend. Keep non-null source interfaces.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kTileFeatherMetal="";
inline constexpr const char* kTileFeatherVulkan="";
#else
inline constexpr const char* kTileFeatherMetal=R"MSL(#include <metal_stdlib>
using namespace metal;
struct Pixel { float4 color,depthRange; uint4 masks; };
struct Params { uint4 viewport; uint4 tile; };
bool validColor(float4 c){
    return all(isfinite(c))&&min(c.x,min(c.y,c.z))>=0.f&&
        max(c.x,max(c.y,c.z))<=65504.f&&c.w>=0.f&&c.w<=1.f;
}
kernel void cs_main(device const Pixel* pixels [[buffer(0)]],
                    device Pixel* feathered [[buffer(1)]],
                    constant Params& p [[buffer(8)]],
                    texture2d<float,access::read> nativeScene [[texture(4)]],
                    uint id [[thread_position_in_grid]]){
    uint w=p.viewport.x,h=p.viewport.y,x=p.viewport.z,y=p.viewport.w;
    uint tw=p.tile.x,th=p.tile.y,radius=p.tile.w>>8u;
    if(!w||!h||!tw||!th||tw>32u||th>32u||x>=w||y>=h||
       tw>w-x||th>h-y||id>=tw*th||radius==0u||radius>8u||
       nativeScene.get_width()!=w||nativeScene.get_height()!=h)return;
    uint lx=id%tw,ly=id/tw,d=radius;
    if(x)d=min(d,lx);
    if(y)d=min(d,ly);
    if(tw<w-x)d=min(d,tw-1u-lx);
    if(th<h-y)d=min(d,th-1u-ly);
    Pixel q=pixels[id];
    if(d==radius){feathered[id]=q;return;}
    if(d==0u||!validColor(q.color)){q.masks.z=0u;feathered[id]=q;return;}
    uint2 coord=uint2(x+lx,(p.tile.w&1u)!=0u?y+ly:h-1u-y-ly);
    float4 nativeColor=nativeScene.read(coord);
    if(!validColor(nativeColor)){q.masks.z=0u;feathered[id]=q;return;}
    float t=float(d)/float(radius),a=t*t*(3.f-2.f*t);
    q.color=mix(nativeColor,q.color,a);feathered[id]=q;
}
)MSL";
// TextureResources compute body: the Vulkan backend prepends #version 450
// (VkCompute.cpp contract). A second #version fails glslang on every device.
inline constexpr const char* kTileFeatherVulkan=R"GLSL(
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
layout(set=0,binding=4) uniform sampler2D nativeScene;
struct Pixel { vec4 color,depthRange; uvec4 masks; };
struct Params { uvec4 viewport; uvec4 tile; };
layout(std430,set=0,binding=12) readonly buffer PixelRecords {Pixel data[];} pixels;
layout(std430,set=0,binding=13) writeonly buffer FeatherRecords {Pixel data[];} feathered;
layout(std140,set=0,binding=16) uniform ParameterBlock {Params p;} args;
bool validColor(vec4 c){
    return !any(isnan(c))&&!any(isinf(c))&&min(c.x,min(c.y,c.z))>=0.0&&
        max(c.x,max(c.y,c.z))<=65504.0&&c.w>=0.0&&c.w<=1.0;
}
void main(){
    Params p=args.p;
    uint id=gl_GlobalInvocationID.x,w=p.viewport.x,h=p.viewport.y,x=p.viewport.z,y=p.viewport.w;
    uint tw=p.tile.x,th=p.tile.y,radius=p.tile.w>>8u;
    if(w==0u||h==0u||tw==0u||th==0u||tw>32u||th>32u||x>=w||y>=h||
       tw>w-x||th>h-y||id>=tw*th||radius==0u||radius>8u||
       any(notEqual(textureSize(nativeScene,0),ivec2(w,h))))return;
    uint lx=id%tw,ly=id/tw,d=radius;
    if(x!=0u)d=min(d,lx);
    if(y!=0u)d=min(d,ly);
    if(tw<w-x)d=min(d,tw-1u-lx);
    if(th<h-y)d=min(d,th-1u-ly);
    Pixel q=pixels.data[id];
    if(d==radius){feathered.data[id]=q;return;}
    if(d==0u||!validColor(q.color)){q.masks.z=0u;feathered.data[id]=q;return;}
    ivec2 coord=ivec2(x+lx,(p.tile.w&1u)!=0u?y+ly:h-1u-y-ly);
    vec4 nativeColor=texelFetch(nativeScene,coord,0);
    if(!validColor(nativeColor)){q.masks.z=0u;feathered.data[id]=q;return;}
    float t=float(d)/float(radius),a=t*t*(3.0-2.0*t);
    q.color=mix(nativeColor,q.color,a);feathered.data[id]=q;
}
)GLSL";
#endif
} // namespace aiverse::render::macro
