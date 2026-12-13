// Bounded multiplexed discovery: one light-face candidate per source
// sample, phase rotates assignment among active maps. No visibility claim
// for omitted receivers; all missing shadow taps still use fallback.
#pragma once
#include "VirtualShadowLocalRaster.h"
#include "engine/gfx/VirtualTextureFeedback.h"
#include <string>

namespace aiverse::render {
struct alignas(16) LocalShadowFeedbackUniforms {
    mat4 inverseViewProj;
    float4 source{},grid{},control{}; // width,height,clip convention,flipY; grid; count,phase
    std::array<mat4,kLocalShadowLayers> projections{};
    std::array<float4,kLocalShadowLayers> layers{}; // x = actual layer
};
static_assert(sizeof(LocalShadowFeedbackUniforms)==(7+5*kLocalShadowLayers)*16);
inline bool localShadowMakeFeedbackUniforms(const LocalShadowProjectionSet& set,
        const mat4& vp,int width,int height,int w,int h,bool zeroToOne,bool flipY,
        unsigned phase,LocalShadowFeedbackUniforms& out){
    out={};
    if(!set.valid()||width<1||height<1||w<1||h<1||w>width||h>height)return false;
    for(float a:vp.m)if(!std::isfinite(a))return false;
    const auto inv=vp.inverse(),check=vp*inv;
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)
        if(!std::isfinite(check.at(r,c))||std::abs(check.at(r,c)-(r==c?1.f:0.f))>.02f)return false;
    LocalShadowFeedbackUniforms u{};
    u.inverseViewProj=inv;
    u.source={float(width),float(height),zeroToOne?1.f:0.f,flipY?1.f:0.f};
    u.grid={float(w),float(h),w<width?((phase&1u)?.25f:-.25f):0.f,
        h<height?((phase&2u)?.25f:-.25f):0.f};
    size_t count=0;
    for(size_t layer=0;layer<set.frame.maps.size();++layer){
        if(!set.frame.maps[layer].valid())continue;
        if(!set.projections[layer].matrix(true,u.projections[count]))return false;
        u.layers[count++]={float(layer),0,0,0};
    }
    u.control={float(count),float(phase%count),0,0};
    out=u;return true;
}
namespace local_vsm_feedback_shader {
inline constexpr char vs[]=R"(
layout(location=0) in vec2 a_pos;
out vec2 v_screen;
void main(){v_screen=a_pos*.5+.5;gl_Position=vec4(a_pos,0,1);}
)";
inline constexpr char body[]=R"(
    vec2 sampleScreen=screen+grid.zw/grid.xy;
    vec2 pixel=clamp(floor(sampleScreen*source.xy),vec2(0.0),source.xy-1.0);
    vec2 uv=(pixel+.5)/source.xy;
    float z=LFB_DEPTH(uv);
    if(!(z>=0.0&&z<1.0))LFB_RETURN(vec4(0.0));
    vec4 h=inverseViewProj*vec4(uv*2.0-1.0,source.z>.5?z:z*2.0-1.0,1.0);
    if(!LFB_FINITE(h)||h.w<=1e-8)LFB_RETURN(vec4(0.0));
    vec3 world=h.xyz/h.w;
    int count=int(control.x);
    if(count<1||count>16)LFB_RETURN(vec4(0.0));
    // Feedback-grid coordinates, not source-pixel stride: even decimated
    // captures distribute work across all registered maps.
    ivec2 cell=ivec2(clamp(floor(screen*grid.xy),vec2(0.0),grid.xy-1.0));
    int pick=(cell.x+cell.y*3+int(control.y))%count;
    vec4 q=LFB_PROJECTION(pick)*vec4(world,1.0);
    if(!LFB_FINITE(q)||q.w<=0.0)LFB_RETURN(vec4(0.0));
    vec3 ndc=q.xyz/q.w;
    if(!LFB_FINITE(ndc)||abs(ndc.x)>1.0||abs(ndc.y)>1.0||ndc.z<0.0||ndc.z>1.0)
        LFB_RETURN(vec4(0.0));
    ivec2 page=ivec2(clamp(floor((ndc.xy*.5+.5)*128.0),vec2(0.0),vec2(127.0)));
    LFB_RETURN(LFB_ENCODE(ivec4(page,0,int(LFB_LAYER(pick)))));
)";
inline std::string glsl(){
    std::string s=R"(
layout(std140) uniform U0 {
    mat4 inverseViewProj;
    vec4 source,grid,control;
    mat4 projections[16];
    vec4 layers[16];
};
uniform highp sampler2D tex0;
in vec2 v_screen;
layout(location=0) out vec4 outFeedback;
#define LFB_FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
#define LFB_DEPTH(uv) texelFetch(tex0,ivec2(vec2((uv).x,source.w>.5?1.0-(uv).y:(uv).y)*source.xy),0).r
#define LFB_RETURN(v) {outFeedback=(v);return;}
#define LFB_ENCODE(v) aiverseEncodeFeedback(v)
#define LFB_PROJECTION(i) projections[i]
#define LFB_LAYER(i) layers[i].x
)";
    s+=gfx::kVirtualTextureFeedbackGLSL;
    s+="\nvoid main(){vec2 screen=v_screen;\n";s+=body;s+="}\n";return s;
}
inline std::string metal(){
    std::string s=R"(
#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define ivec4 int4
#define LFB_FINITE(v) all(isfinite(v))
#define LFB_DEPTH(uv) tex0.sample(nearestDepth,float2((uv).x,source.w>.5?1.0-(uv).y:(uv).y))
#define LFB_RETURN(v) return (v)
#define LFB_ENCODE(v) aiverse_encode_feedback(v)
#define LFB_PROJECTION(i) u.projections[i]
#define LFB_LAYER(i) u.layers[i].x
struct U0 {
    float4x4 inverseViewProj;
    float4 source,grid,control;
    float4x4 projections[16];
    float4 layers[16];
};
struct In{float2 p [[attribute(0)]];};
struct Out{float4 pos [[position]];float2 screen;};
vertex Out vs_main(In v [[stage_in]]){Out o;o.pos=float4(v.p,0,1);o.screen=v.p*.5+.5;return o;}
)";
    s+=gfx::kVirtualTextureFeedbackMSL;
    s+=R"(
fragment float4 fs_main(Out in [[stage_in]],constant U0& u [[buffer(1)]],depth2d<float> tex0 [[texture(0)]]){
    constexpr sampler nearestDepth(coord::normalized,address::clamp_to_edge,filter::nearest);
    const float2 screen=in.screen;
    const float4x4 inverseViewProj=u.inverseViewProj;
    const float4 source=u.source,grid=u.grid,control=u.control;
)";
    s+=body;s+="}\n";return s;
}
}
} // namespace aiverse::render
