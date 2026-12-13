// GLSL of the RHI (GLSL ES 3.00 bodies, uniform blocks "U<slot>", samplers "tex<slot>") -> SPIR-V for Vulkan.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "VkGlslText.h"

namespace aiverse::gfx::vk {

struct SpirvProgram {
    std::vector<uint32_t> vertex, fragment;
    uint32_t shadowSlots = 0;   // texture slots declared as sampler2DShadow (unset ones get a depth dummy)
    std::string error;
};
// Folder for the on-disk program cache (created when missing); empty disables it. Entries are keyed by the
// GLSL, the target, the optimizer setting and kSpirvCacheVersion (bump when translation/compiler output changes).
void setShaderCacheDir(const std::string& dir);
// Identifier of this build of the GLSL translator / compiler (hex of its compile date and time): the
// desktop default cache keeps programs per translator build.
std::string shaderTranslatorBuildId();
// Compiles and links both stages (varyings get matching locations by name). Thread-safe.
bool compileProgram(const std::string& vertexBody, const std::string& fragmentBody, bool linearTarget, SpirvProgram& out);
// Explicit Vulkan compute shader: caller writes GLSL 4.50 body with
// layout(set=0,binding=0..3,rgba8/rgba16f) uniform image2D imageN,
// sampled tex at bindings 4..11, storage buffers 12..15 and UBO at 16.
// Uses local_size_x = 64 unless the source provides its own layout.
bool compileComputeProgram(const std::string& glslBody, std::vector<uint32_t>& spv,
                           std::string& error);

// Same body contract as above plus `#extension GL_EXT_ray_query` (GLSL 460, SPIR-V 1.4) and the
// acceleration structure at binding 17: `layout(set=0,binding=17) uniform accelerationStructureEXT`.
// For VulkanComputeLayout::TextureResourcesRayQuery; CPU-only, usable by shader tests.
bool compileRayQueryComputeProgram(const std::string& glslBody, std::vector<uint32_t>& spv,
                                   std::string& error);

// Separate GLSL450 compute compiler. The source is a complete shader with
// #version and explicit layout(set=0,binding=N) storage buffers. No legacy
// vertex/fragment translation is applied (critical for std430 byte parity).
// Compilation is CPU-only, shared by Vulkan RHI and shader validation tests.
bool compileComputeProgram(const std::string& source,
                           std::vector<uint32_t>& spirv,
                           std::string* error = nullptr);

} // namespace aiverse::gfx::vk
