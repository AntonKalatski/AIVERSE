// Ray tracing debug view (RtScene): one camera ray per pixel through the scene TLAS with an
// inline ray query, written to an RGBA8 storage image, then drawn full screen.
// GLSL compute: Vulkan VulkanComputeLayout::TextureResourcesRayQuery (storage image binding 0,
// std140 uniform block binding 16, TLAS binding 17); compiled by
// vk::compileRayQueryComputeProgram, which adds #version 460 + GL_EXT_ray_query.
// The Metal compute kernel is in RtDebugShadersMetal.h (<metal_raytracing>, verify on a Mac).
//
// Uniform block (std140, 112 bytes) shared by both kernels:
//   mat4 invViewProj; vec4 eye (xyz); vec4 params (width, height, mode, maxDistance);
//   vec4 params2 (near clip z: -1 GL/Vulkan, 0 Metal; 0; 0; 0)
// Modes (RtDebugView): 1 instance (userId colour), 2 hit distance, 3 visibility mask class,
// 4 primitive. Miss: dark blue gradient. Pixel (x, y): y = 0 is the top row.
#pragma once
#include "engine/gfx/MetalShaderSource.h"

namespace aiverse::render::rt_debug {

struct Uniforms {
    float invViewProj[16];
    float eye[4];
    float params[4];
    float params2[4];
};
static_assert(sizeof(Uniforms) == 112);

#if defined(__EMSCRIPTEN__)
inline constexpr const char* kComputeGlsl = "";
#else
inline constexpr const char* kComputeGlsl = R"(
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(set = 0, binding = 0, rgba8) uniform writeonly image2D image0;
layout(set = 0, binding = 16, std140) uniform U { mat4 invViewProj; vec4 eye; vec4 params; vec4 params2; } u;
layout(set = 0, binding = 17) uniform accelerationStructureEXT scene;

vec3 hashColor(uint v) {
    v = v * 747796405u + 2891336453u;
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    v = (v >> 22u) ^ v;
    return vec3(float(v & 255u), float((v >> 8u) & 255u), float((v >> 16u) & 255u)) / 255.0 * 0.75 + 0.2;
}

// Nearest hit; alpha-tested (non-opaque) candidates are accepted as hits in this view.
bool traceScene(vec3 o, vec3 d, uint cullMask, out float t, out uint custom, out uint prim) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, scene, gl_RayFlagsNoneEXT, cullMask, o, 0.0, d, 1.0e30);
    while (rayQueryProceedEXT(q)) {
        if (rayQueryGetIntersectionTypeEXT(q, false) == gl_RayQueryCandidateIntersectionTriangleEXT)
            rayQueryConfirmIntersectionEXT(q);
    }
    t = 0.0; custom = 0u; prim = 0u;
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    t = rayQueryGetIntersectionTEXT(q, true);
    custom = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true));
    prim = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true)) +
           uint(rayQueryGetIntersectionGeometryIndexEXT(q, true)) * 65537u;
    return true;
}

void main() {
    uvec2 p = gl_GlobalInvocationID.xy;
    if (p.x >= uint(u.params.x) || p.y >= uint(u.params.y)) return;
    vec2 ndc = vec2((float(p.x) + 0.5) / u.params.x * 2.0 - 1.0, 1.0 - (float(p.y) + 0.5) / u.params.y * 2.0);
    vec4 n = u.invViewProj * vec4(ndc, u.params2.x, 1.0);
    vec4 f = u.invViewProj * vec4(ndc, 1.0, 1.0);
    vec3 o = n.xyz / n.w, d = normalize(f.xyz / f.w - o);
    int mode = int(u.params.z + 0.5);
    float t; uint custom, prim;
    vec3 c = mix(vec3(0.02, 0.03, 0.08), vec3(0.08, 0.12, 0.25), 0.5 + 0.5 * d.y);
    if (traceScene(o, d, 0xFFu, t, custom, prim)) {
        if (mode == 2) {
            float x = clamp(t / max(u.params.w, 1.0e-3), 0.0, 1.0);
            c = mix(vec3(1.0, 0.95, 0.6), vec3(0.1, 0.15, 0.6), x) * (0.85 + 0.15 * fract(t));
        } else if (mode == 3) {
            float to, tt, ta; uint cu, pr;
            bool ho = traceScene(o, d, 1u, to, cu, pr);
            bool ht = traceScene(o, d, 2u, tt, cu, pr);
            bool ha = traceScene(o, d, 4u, ta, cu, pr);
            c = vec3(0.6);   // instance with no published class bit
            if (ho && abs(to - t) <= 1.0e-4 * max(1.0, t)) c = vec3(0.85, 0.85, 0.85);
            else if (ha && abs(ta - t) <= 1.0e-4 * max(1.0, t)) c = vec3(0.2, 0.85, 0.25);
            else if (ht && abs(tt - t) <= 1.0e-4 * max(1.0, t)) c = vec3(0.25, 0.45, 1.0);
        } else if (mode == 4) {
            c = hashColor(prim * 2654435761u + custom);
        } else {
            c = hashColor(custom + 1u);
        }
    }
    imageStore(image0, ivec2(p), vec4(c, 1.0));
}
)";
#endif

// Full-screen display of the debug image (GLSL ES 3.00 bodies + MSL). Texture row 0 = top.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kBlitVertex = "";
#else
inline constexpr const char* kBlitVertex = R"(
layout(location = 0) in vec2 a_pos;
out vec2 v_uv;
void main() {
    v_uv = vec2(a_pos.x * 0.5 + 0.5, 0.5 - a_pos.y * 0.5);
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
)";
#endif
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kBlitFragment = "";
#else
inline constexpr const char* kBlitFragment = R"(
uniform sampler2D tex0;
in vec2 v_uv;
out vec4 o_color;
void main() { o_color = vec4(texture(tex0, v_uv).rgb, 1.0); }
)";
#endif
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kBlitMetal = "";
#else
inline constexpr const char* kBlitMetal = R"(
#include <metal_stdlib>
using namespace metal;
struct VIn { float2 pos [[attribute(0)]]; };
struct VOut { float4 position [[position]]; float2 uv; };
vertex VOut vs_main(VIn in [[stage_in]]) {
    VOut out;
    out.position = float4(in.pos, 0.0, 1.0);
    out.uv = float2(in.pos.x * 0.5 + 0.5, 0.5 - in.pos.y * 0.5);
    return out;
}
fragment float4 fs_main(VOut in [[stage_in]], texture2d<float> tex0 [[texture(0)]], sampler samp [[sampler(0)]]) {
    return float4(tex0.sample(samp, in.uv).rgb, 1.0);
}
)";
#endif

} // namespace aiverse::render::rt_debug
