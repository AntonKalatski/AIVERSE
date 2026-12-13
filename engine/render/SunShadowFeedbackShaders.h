// Exact VT feedback IDs from resolved scene depth. One shared selection
// body for GLSL/MSL; no material, lighting or postprocess colour conversion.
#pragma once
#include "SunShadowProjection.h"
#include "SunShadowSelectionShaders.h"
#include <array>
#include <string>

namespace aiverse::render {
struct alignas(16) SunVsmFeedbackUniforms {
    mat4 inverseViewProj;
    float4 eye,right,up,towardsSun,depthRange,source;
    std::array<float4,kSunVsmLevels> windows{};
    float4 grid{}; // actual feedback extent, sub-cell offsets in feedback pixels
};
static_assert(sizeof(SunVsmFeedbackUniforms)==(4+7+kSunVsmLevels)*16);

// Rotate four deterministic sub-cell samples only on decimated axes.
// An undecimated axis always addresses the exact original pixel centre.
inline float2 sunVsmFeedbackPhase(int width,int height,int w,int h,unsigned phase){
    return {w<width?((phase&1u)?.25f:-.25f):0.f,
            h<height?((phase&2u)?.25f:-.25f):0.f};
}
inline bool sunVsmMakeFeedbackUniforms(const SunVsmProjection& p,const SunVsmFrame& f,
        const mat4& viewProj,float3 eye,int width,int height,bool zeroToOne,SunVsmFeedbackUniforms& out,
        int feedbackWidth=0,int feedbackHeight=0,unsigned phase=0) {
    if(!p.valid()||!f.valid()||f.spaceRevision!=p.spaceRevision||width<1||height<1||
       !sunVsmFinitePoint(eye))return false;
    const int w=feedbackWidth?feedbackWidth:width,h=feedbackHeight?feedbackHeight:height;
    if(w<1||h<1||w>width||h>height)return false;
    for(float a:viewProj.m)if(!std::isfinite(a))return false;
    const auto inv=viewProj.inverse(),identity=viewProj*inv;
    for(int col=0;col<4;++col)for(int row=0;row<4;++row){
        const float v=identity.at(row,col);
        if(!std::isfinite(v)||std::abs(v-(row==col?1.f:0.f))>.02f)return false;
    }
    out={};out.inverseViewProj=inv;
    out.eye={eye.x,eye.y,eye.z,0};
    out.right={p.right.x,p.right.y,p.right.z,0};
    out.up={p.up.x,p.up.y,p.up.z,0};
    out.towardsSun={p.towardsSun.x,p.towardsSun.y,p.towardsSun.z,0};
    out.depthRange={p.minLightZ,p.maxLightZ,0,0};
    out.source={float(width),float(height),zeroToOne?1.f:0.f,0};
    const auto offset=sunVsmFeedbackPhase(width,height,w,h,phase);
    out.grid={float(w),float(h),offset.x,offset.y};
    for(int l=0;l<kSunVsmLevels;++l){
        const auto& w=f.windows[size_t(l)];
        out.windows[size_t(l)]={float(w.minX),float(w.minY),float(sunVsmPageSpan(l)),float(sunVsmTexel(l))};
    }
    return true;
}
namespace sun_vsm_feedback_shader {
inline constexpr char vs[]=R"(
layout(location=0) in vec2 a_pos;
out vec2 v_screen;
void main(){v_screen=a_pos*.5+.5;gl_Position=vec4(a_pos,0.0,1.0);}
)";
inline constexpr const char* shared=sun_vsm_selection_shader::source;
inline constexpr char body[]=R"(
    // Sample an actual source pixel, not interpolated depth. Grid spacing
    // affects discovery only; footprint below remains one SOURCE pixel.
    vec2 sampleScreen=screen+grid.zw/grid.xy;
    vec2 uv=(clamp(floor(sampleScreen*source.xy),vec2(0.0),source.xy-1.0)+.5)/source.xy;
    float z=VSM_DEPTH(uv);
    if(!(z>=0.0&&z<1.0))VSM_RETURN(vec4(0.0));
    vec4 h=vsmWorld(inverseViewProj,uv,z,source.z);
    vec4 hx=vsmWorld(inverseViewProj,uv+vec2(1.0/source.x,0.0),z,source.z);
    vec4 hy=vsmWorld(inverseViewProj,uv+vec2(0.0,1.0/source.y),z,source.z);
    if(!vsmWorldValid(h)||!vsmWorldValid(hx)||!vsmWorldValid(hy))VSM_RETURN(vec4(0.0));
    vec3 world=h.xyz/h.w;
    vec3 q=vsmLight(world,right.xyz,up.xyz,towardsSun.xyz);
    if(!VSM_FINITE(q)||q.z<depthRange.x||q.z>depthRange.y)VSM_RETURN(vec4(0.0));
    vec2 qx=vsmLight(hx.xyz/hx.w,right.xyz,up.xyz,towardsSun.xyz).xy;
    vec2 qy=vsmLight(hy.xyz/hy.w,right.xyz,up.xyz,towardsSun.xyz).xy;
    float footprint=max(length(qx-q.xy),length(qy-q.xy));
    float dist=length(world-eye.xyz);
    if(!VSM_FINITE(vec2(footprint,dist)))VSM_RETURN(vec4(0.0));
    int bestLevel=vsmChooseLevel(q.xy,dist,footprint,windows);
    if(bestLevel<0)VSM_RETURN(vec4(0.0));
    ivec2 best=ivec2(floor(q.xy/windows[bestLevel].z));
    ivec2 wrapped=(best%128+128)%128;
    VSM_RETURN(VSM_ENCODE(ivec4(wrapped,0,bestLevel)));
)";
inline std::string glsl(){
    std::string s=R"(
layout(std140) uniform U0 {
    mat4 inverseViewProj;
    vec4 eye,right,up,towardsSun,depthRange,source;
    vec4 windows[8];
    vec4 grid;
};
uniform highp sampler2D tex0;
in vec2 v_screen;
layout(location=0) out vec4 outFeedback;
#define VSM_FN
#define VSM_MAT mat4
#define VSM_WINDOWS vec4 windows[8]
#define VSM_FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
#define VSM_OUTSIDE(v) (any(lessThan(v,vec2(1.0)))||any(greaterThanEqual(v,vec2(127.0))))
#define VSM_DEPTH(uv) texelFetch(tex0,ivec2((uv)*source.xy),0).r
#define VSM_RETURN(v) {outFeedback=(v);return;}
#define VSM_ENCODE(v) aiverseEncodeFeedback(v)
)";
    s+=gfx::kVirtualTextureFeedbackGLSL;s+=shared;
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
#define VSM_FN inline
#define VSM_MAT float4x4
#define VSM_WINDOWS constant float4* windows
#define VSM_FINITE(v) all(isfinite(v))
#define VSM_OUTSIDE(v) (any((v)<float2(1.0))||any((v)>=float2(127.0)))
#define VSM_DEPTH(uv) tex0.sample(nearestDepth,float2((uv).x,1.0-(uv).y))
#define VSM_RETURN(v) return (v)
#define VSM_ENCODE(v) aiverse_encode_feedback(v)
struct U0 {
    float4x4 inverseViewProj;
    float4 eye,right,up,towardsSun,depthRange,source;
    float4 windows[8];
    float4 grid;
};
struct In {float2 p [[attribute(0)]];};
struct Out {float4 pos [[position]];float2 screen;};
vertex Out vs_main(In v [[stage_in]]){
    Out o;o.pos=float4(v.p,0,1);o.screen=v.p*.5+.5;return o;
}
)";
    s+=gfx::kVirtualTextureFeedbackMSL;s+=shared;
    s+=R"(
fragment float4 fs_main(Out in [[stage_in]],constant U0& u [[buffer(1)]],
                       depth2d<float> tex0 [[texture(0)]]) {
    constexpr sampler nearestDepth(coord::normalized,address::clamp_to_edge,filter::nearest);
    const float2 screen=in.screen;
    const float4x4 inverseViewProj=u.inverseViewProj;
    const float4 eye=u.eye,right=u.right,up=u.up,towardsSun=u.towardsSun,
                 depthRange=u.depthRange,source=u.source,grid=u.grid;
#define windows u.windows
)";
    s+=body;s+="\n#undef windows\n}\n";return s;
}
}
} // namespace aiverse::render
