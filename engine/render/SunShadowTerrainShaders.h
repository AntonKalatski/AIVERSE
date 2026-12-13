// Native terrain depth-only VSM. Keep position calculation in exact step
// with GameTerrainShaders.h; only the final projection is the page matrix.
#pragma once
namespace aiverse::render::sun_vsm_terrain_shader {
inline constexpr const char* vs=R"(
layout(std140) uniform U0 { mat4 pageMatrix; vec4 primaryEye; vec4 morphRange; };
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_morph;
void main(){
    vec3 p=a_pos;
    float dist=length(primaryEye.xyz-p);
    float k=clamp((dist-morphRange.x)/max(morphRange.y-morphRange.x,0.001),0.0,1.0);
    p.y=mix(p.y,a_morph.x,k);
    gl_Position=pageMatrix*vec4(p,1.0);
}
)";
inline constexpr const char* fs=R"(void main(){})";
inline constexpr const char* msl=R"(
#include <metal_stdlib>
using namespace metal;
struct U0 { float4x4 pageMatrix; float4 primaryEye; float4 morphRange; };
struct VIn { float3 pos [[attribute(0)]]; float2 morph [[attribute(1)]]; };
struct VOut { float4 pos [[position]]; };
vertex VOut vs_main(VIn in [[stage_in]],constant U0& u [[buffer(1)]]){
    float3 p=in.pos;
    float dist=length(u.primaryEye.xyz-p);
    float k=clamp((dist-u.morphRange.x)/max(u.morphRange.y-u.morphRange.x,0.001),0.0,1.0);
    p.y=mix(p.y,in.morph.x,k);
    VOut o;o.pos=u.pageMatrix*float4(p,1.0);return o;
}
)";
} // namespace aiverse::render::sun_vsm_terrain_shader
