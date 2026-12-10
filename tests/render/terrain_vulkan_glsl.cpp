// Vulkan SPIR-V build of every terrain shader variant through the real
// backend translator (vk::compileProgram: translateGlsl -> glslang 4.50 ->
// SPIR-V, both stages linked). The 2026-12-05 "patch" identifier in the
// shared stochastic tiling kernel is a keyword in GLSL 4.50 as well, so
// Android / desktop Vulkan lost every terrain tier too.
#include "engine/gfx/vulkan/VkShaderCompiler.h"
#include "tests/render/TerrainGlslVariants.h"
#include <cstdio>

int main() {
    aiverse::gfx::vk::setShaderCacheDir("");  // compile for real, never a cached program
    int failed = 0, total = 0;
    for (const TerrainGlslBody& b : terrainGlslBodies(TerrainGlslTarget::Vulkan)) {
        ++total;
        aiverse::gfx::vk::SpirvProgram prog;
        if (!aiverse::gfx::vk::compileProgram(b.vertex, b.fragment, b.linear, prog) ||
            prog.vertex.empty() || prog.fragment.empty()) {
            ++failed;
            std::printf("FAIL vulkan-%s: %s\n", b.name.c_str(), prog.error.c_str());
        }
    }
    std::printf("%d/%d terrain Vulkan programs compile and link: %s\n", total - failed, total, failed ? "FAIL" : "PASS");
    return failed ? 1 : 0;
}
