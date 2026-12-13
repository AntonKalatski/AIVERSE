// GLSL of the RHI (GLSL ES 3.00 bodies, uniform blocks "U<slot>", samplers "tex<slot>") -> Vulkan GLSL 4.50
// text. No compiler dependency: also built into the web runtime for the WebGPU backend (docs/webgpu.md).
#pragma once
#include <cstdint>
#include <string>

namespace aiverse::gfx::vk {

// Descriptor set 0: uniform block U<slot> at binding <slot>, sampler tex<slot> at kTextureBinding0 + slot.
constexpr int kUniformSlots = 8;
constexpr int kTextureBinding0 = 8;
constexpr int kMaxTextureSlots = 32;

// The body as Vulkan GLSL 4.50: explicit bindings, gl_VertexIndex / gl_InstanceIndex, and in the vertex
// stage a wrapper of main() that maps clip z from GL [-1, 1] to Vulkan [0, 1] (depth values equal GL's).
std::string translateGlsl(const std::string& body, bool vertex, bool linearTarget, uint32_t* shadowSlots = nullptr);  // shadowSlots |= sampler2DShadow slots

// Devices without R8G8B8A8_USCALED vertex fetch read UByte4 attributes as
// UNORM (0..1): the vertex body's vec4 inputs at `locations` (bit mask) get
// rescaled by 255 before main() runs.
std::string scaleUByte4Inputs(const std::string& vertexBody, uint32_t locations);

// FNV-1a 64 of a final GLSL text: the shader corpus file name and the WGSL pack key (docs/webgpu.md).
uint64_t glslTextHash(const std::string& glsl);

} // namespace aiverse::gfx::vk
