// Engine-contract GLSL bodies (GLSL ES 3.00 without #version, U<slot> blocks, tex<slot> samplers) of the
// WebGPU smoke app. Shared with tests/webgpu/webgpu_smoke_corpus.cpp, which writes their final Vulkan GLSL
// into a shader corpus so tools/webgpu/wgsl_pack.py can pack the WGSL the browser needs (docs/webgpu.md).
#pragma once

namespace aiverse::webgpu_smoke {

// Pass A: a full-target triangle from gl_VertexID; colour = clip position mapped to 0..1 (red right, green up).
inline const char* kGradientVertex = R"(
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
inline const char* kGradientFragment = R"(
in vec2 v_uv;
out vec4 o_color;
void main() { o_color = vec4(v_uv, 0.0, 1.0); }
)";

// Pass B: an indexed quad from a vertex buffer samples pass A's render target, tinted by U0.
inline const char* kQuadVertex = R"(
layout(location = 0) in vec2 a_pos;
out vec2 v_uv;
void main() {
    v_uv = a_pos * 0.5 + 0.5;
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
)";
inline const char* kQuadFragment = R"(
layout(std140) uniform U0 { vec4 u_tint; };
uniform sampler2D tex0;
in vec2 v_uv;
out vec4 o_color;
void main() { o_color = texture(tex0, v_uv) * u_tint; }
)";

} // namespace aiverse::webgpu_smoke
