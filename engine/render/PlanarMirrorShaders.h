// Planar mirror surface (Renderer3DMirror.cpp): the mirror rectangle in the main pass shows the
// reflection target, sampled at the fragment's screen position. The reflection was drawn with
// clip-space x flipped (keeps the triangle winding of the mirrored view), so u is flipped back.
// The target holds the same colour space as the main scene (linear HDR or display LDR): no encode.
// Masked mirrors (wet surfaces, PlanarMirror::maskTexture): alpha = mask.r * water Fresnel, blended
// over the shaded surface; unmasked mirrors write alpha 1 (opaque, as before).
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"

namespace aiverse::render::planar_mirror_shader {

AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kVertex,
    R"(
layout(std140) uniform U0 { mat4 u_viewProj; vec4 u_tint; vec4 u_screen; vec4 u_cam; vec4 u_normal; };
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_uv;
out vec2 v_uv;
out vec3 v_world;
void main() {
    v_uv = a_uv;
    v_world = a_pos;
    gl_Position = u_viewProj * vec4(a_pos, 1.0);
}
)");

AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kFragment,
    R"(
layout(std140) uniform U0 { mat4 u_viewProj; vec4 u_tint; vec4 u_screen; vec4 u_cam; vec4 u_normal; };
uniform mediump sampler2D tex0;
uniform mediump sampler2D tex1;
in vec2 v_uv;
in vec3 v_world;
out vec4 o_color;
void main() {
    vec2 uv = gl_FragCoord.xy * u_screen.xy;
    uv.x = 1.0 - uv.x;
    float a = 1.0;
    if (u_screen.z > 0.5) {
        float c = clamp(dot(normalize(u_cam.xyz - v_world), u_normal.xyz), 0.0, 1.0);
        a = texture(tex1, v_uv).r * (0.02 + 0.98 * pow(1.0 - c, 5.0));
    }
    o_color = vec4(texture(tex0, uv).rgb * u_tint.rgb, a);
}
)");

inline constexpr const char* kMetal = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
struct VIn { float3 pos [[attribute(0)]]; float2 uv [[attribute(1)]]; };
struct VOut { float4 position [[position]]; float2 uv; float3 world; };
struct U0 { float4x4 viewProj; float4 tint; float4 screen; float4 cam; float4 normal; };
vertex VOut vs_main(VIn in [[stage_in]], constant U0& u [[buffer(1)]]) {
    VOut out;
    out.position = u.viewProj * float4(in.pos, 1.0);
    out.uv = in.uv;
    out.world = in.pos;
    return out;
}
fragment float4 fs_main(VOut in [[stage_in]],
                        constant U0& u [[buffer(1)]],
                        texture2d<float> tex0 [[texture(0)]],
                        sampler samp [[sampler(0)]],
                        texture2d<float> tex1 [[texture(1)]],
                        sampler samp1 [[sampler(1)]]) {
    float2 uv = in.position.xy * u.screen.xy;
    uv.x = 1.0 - uv.x;
    float a = 1.0;
    if (u.screen.z > 0.5) {
        float c = clamp(dot(normalize(u.cam.xyz - in.world), u.normal.xyz), 0.0, 1.0);
        a = tex1.sample(samp1, in.uv).r * (0.02 + 0.98 * pow(1.0 - c, 5.0));
    }
    return float4(tex0.sample(samp, uv).rgb * u.tint.rgb, a);
}
)");

} // namespace aiverse::render::planar_mirror_shader
