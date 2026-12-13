// GeometryClipmap RHI diagnostic surface/depth shaders.
// Production PBR, shadow receiving, GI and motion receivers remain separate
// integration work. Colour and depth pipelines share exact vertex geometry.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
namespace aiverse::render::shaders {

inline constexpr const char* kGeometryClipmapVS=R"GLSL(
layout(location=0) in vec2 a_grid;
layout(std140) uniform U0 {
    mat4 u_vp;
    ivec4 u_level;
    vec4 u_atlas;
    vec4 u_parent;
    vec4 u_options;
    ivec4 u_mask;
};
uniform highp sampler2DArray tex0;
out highp vec3 v_position;
float sampleHeight(ivec2 p,ivec2 base,int layer,int side) {
    return texelFetch(tex0,ivec3((p+base)%side,layer),0).r;
}
void main() {
    ivec2 grid=ivec2(a_grid);
    int side=int(u_atlas.z), layer=int(u_level.w);
    float h=sampleHeight(grid,ivec2(u_atlas.xy),layer,side);
    int edge=min(min(grid.x,grid.y),min(side-1-grid.x,side-1-grid.y));
    if(u_atlas.w>0.0 && float(edge)<u_atlas.w) {
        float weight=1.0-smoothstep(0.0,u_atlas.w,float(edge));
        if(u_mask.x>0) {
            ivec2 phase=(u_mask.yz+grid*u_level.z)%u_mask.x;
            int distance=min(min(phase.x,phase.y),min(u_mask.x-phase.x,u_mask.x-phase.y));
            weight*=smoothstep(0.0,float(u_level.z)*u_atlas.w,float(distance));
        }
        ivec2 p=grid+ivec2(u_parent.xy);
        ivec2 cell=p/2;
        vec2 f=vec2(p%2)*0.5;
        ivec2 base=ivec2(u_parent.zw);
        float a=sampleHeight(cell,base,layer+1,side);
        float b=sampleHeight(cell+ivec2(1,0),base,layer+1,side);
        float c=sampleHeight(cell+ivec2(1,1),base,layer+1,side);
        float d=sampleHeight(cell+ivec2(0,1),base,layer+1,side);
        float coarse=f.x>=f.y ? a+(b-a)*f.x+(c-b)*f.y : a+(d-a)*f.y+(c-d)*f.x;
        if(weight>0.0 && any(notEqual(p%2,ivec2(0))))
            h=clamp(h+(coarse-h)*weight,min(h,coarse),max(h,coarse));
    }
    vec2 xz=vec2(u_level.xy+grid*u_level.z)*0.01;
    v_position=vec3(xz.x,h-u_options.x,xz.y);
    gl_Position=u_vp*vec4(v_position,1.0);
}
)GLSL";

inline constexpr const char* kGeometryClipmapFS=R"GLSL(
layout(std140) uniform U0 {
    mat4 u_vp;
    ivec4 u_level;
    vec4 u_atlas;
    vec4 u_parent;
    vec4 u_options;
    ivec4 u_mask;
};
in highp vec3 v_position;
layout(location=0) out vec4 o_colour;
void main() {
    vec3 n=normalize(cross(dFdx(v_position),dFdy(v_position)));
    if(n.y<0.0)n=-n;
    float light=0.28+0.72*max(0.0,dot(n,normalize(vec3(0.45,0.85,0.30))));
    o_colour=vec4(u_options.yzw*light,1.0);
}
)GLSL";

inline constexpr const char* kGeometryClipmapDepthFS="void main() {}\n";

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kGeometryClipmapMSL="";
#else
inline constexpr const char* kGeometryClipmapMSL=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct U0 {
    float4x4 vp;
    int4 level;
    float4 atlas;
    float4 parent;
    float4 options;
    int4 mask;
};
struct VIn { float2 grid [[attribute(0)]]; };
struct VOut { float4 position [[position]]; float3 world; };
static float sampleHeight(texture2d_array<float,access::read> tex,
                          int2 p,int2 base,int layer,int side) {
    return tex.read(uint2((p+base)%side),uint(layer),0).r;
}
vertex VOut vs_main(VIn in [[stage_in]],constant U0& u [[buffer(1)]],
                     texture2d_array<float,access::read> tex0 [[texture(0)]]) {
    int2 grid=int2(in.grid);
    int side=int(u.atlas.z),layer=int(u.level.w);
    float h=sampleHeight(tex0,grid,int2(u.atlas.xy),layer,side);
    int edge=min(min(grid.x,grid.y),min(side-1-grid.x,side-1-grid.y));
    if(u.atlas.w>0.0 && float(edge)<u.atlas.w) {
        float weight=1.0-smoothstep(0.0,u.atlas.w,float(edge));
        if(u.mask.x>0) {
            int2 phase=(u.mask.yz+grid*u.level.z)%u.mask.x;
            int distance=min(min(phase.x,phase.y),min(u.mask.x-phase.x,u.mask.x-phase.y));
            weight*=smoothstep(0.0,float(u.level.z)*u.atlas.w,float(distance));
        }
        int2 p=grid+int2(u.parent.xy);
        int2 cell=p/2;
        float2 f=float2(p%2)*0.5;
        int2 base=int2(u.parent.zw);
        float a=sampleHeight(tex0,cell,base,layer+1,side);
        float b=sampleHeight(tex0,cell+int2(1,0),base,layer+1,side);
        float c=sampleHeight(tex0,cell+int2(1,1),base,layer+1,side);
        float d=sampleHeight(tex0,cell+int2(0,1),base,layer+1,side);
        float coarse=f.x>=f.y ? a+(b-a)*f.x+(c-b)*f.y : a+(d-a)*f.y+(c-d)*f.x;
        if(weight>0.0 && any(p%2!=int2(0)))
            h=clamp(h+(coarse-h)*weight,min(h,coarse),max(h,coarse));
    }
    float2 xz=float2(u.level.xy+grid*u.level.z)*0.01;
    VOut o;
    o.world=float3(xz.x,h-u.options.x,xz.y);
    o.position=u.vp*float4(o.world,1.0);
    return o;
}
#ifndef AIVERSE_CLIPMAP_DEPTH_ONLY
fragment float4 fs_main(VOut in [[stage_in]],constant U0& u [[buffer(1)]]) {
    float3 n=normalize(cross(dfdx(in.world),dfdy(in.world)));
    if(n.y<0.0)n=-n;
    float light=0.28+0.72*max(0.0,dot(n,normalize(float3(0.45,0.85,0.30))));
    return float4(u.options.yzw*light,1.0);
}
#endif
)MSL";
#endif

// Transition blocks use the same diagnostic fragment shader and depth
// convention as the regular lattice. Integer reconstruction preserves
// the same X/Z rounding before converting to camera-relative metres.
inline constexpr const char* kGeometryClipmapTransitionVS=R"GLSL(
layout(location=0) in vec4 a_worldParts;
layout(location=1) in vec2 a_height;
layout(std140) uniform U0 {
    mat4 u_vp;
    ivec4 u_level;
    vec4 u_atlas;
    vec4 u_parent;
    vec4 u_options;
    ivec4 u_mask;
};
out highp vec3 v_position;
void main() {
    ivec2 world=ivec2(a_worldParts.xy)*65536+ivec2(a_worldParts.zw);
    vec2 xz=vec2(world-u_level.xy)*0.01;
    v_position=vec3(xz.x,a_height.x-u_options.x,xz.y);
    gl_Position=u_vp*vec4(v_position,1.0);
}
)GLSL";

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kGeometryClipmapTransitionMSL="";
#else
inline constexpr const char* kGeometryClipmapTransitionMSL=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct U0 {
    float4x4 vp;
    int4 level;
    float4 atlas;
    float4 parent;
    float4 options;
    int4 mask;
};
struct VIn { float4 worldParts [[attribute(0)]]; float2 height [[attribute(1)]]; };
struct VOut { float4 position [[position]]; float3 world; };
vertex VOut vs_main(VIn in [[stage_in]],constant U0& u [[buffer(1)]]) {
    int2 world=int2(in.worldParts.xy)*65536+int2(in.worldParts.zw);
    float2 xz=float2(world-u.level.xy)*0.01;
    VOut o;
    o.world=float3(xz.x,in.height.x-u.options.x,xz.y);
    o.position=u.vp*float4(o.world,1.0);
    return o;
}
#ifndef AIVERSE_CLIPMAP_DEPTH_ONLY
fragment float4 fs_main(VOut in [[stage_in]],constant U0& u [[buffer(1)]]) {
    float3 n=normalize(cross(dfdx(in.world),dfdy(in.world)));
    if(n.y<0.0)n=-n;
    float light=0.28+0.72*max(0.0,dot(n,normalize(float3(0.45,0.85,0.30))));
    return float4(u.options.yzw*light,1.0);
}
#endif
)MSL";
#endif

} // namespace aiverse::render::shaders
