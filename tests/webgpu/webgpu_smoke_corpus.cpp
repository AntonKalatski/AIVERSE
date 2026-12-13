// Host tool: writes the WebGPU smoke app's programs into a shader corpus, in the layout a native Vulkan run
// with AIVERSE_SHADER_CORPUS_DIR produces (<fnv>.<stage>.glsl + <vfnv>-<ffnv>.pair), without a GPU.
//
//   aiverse_webgpu_smoke_corpus <corpus dir>
//
// Then: tools/webgpu/wgsl_corpus.py --glsl-tool ... and tools/webgpu/wgsl_pack.py (docs/webgpu.md).
#include "engine/gfx/vulkan/VkGlslText.h"
#include "tests/webgpu/webgpu_smoke_shaders.h"

#include <cstdio>
#include <string>

namespace {
bool writeText(const std::string& path, const std::string& text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(text.data(), 1, text.size(), f);
    return std::fclose(f) == 0;
}
std::string hex(uint64_t h) { char b[17]; std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h)); return b; }
}

int main(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "usage: %s <corpus dir>\n", argv[0]); return 2; }
    using namespace aiverse;
    const std::string dir = argv[1];
    const char* programs[][2] = {{webgpu_smoke::kGradientVertex, webgpu_smoke::kGradientFragment},
                                 {webgpu_smoke::kQuadVertex, webgpu_smoke::kQuadFragment}};
    for (const auto& p : programs) {
        // The smoke app sets no GLSL prelude and only RGBA8 targets (linearTarget = false).
        const std::string vs = gfx::vk::translateGlsl(p[0], true, false), fs = gfx::vk::translateGlsl(p[1], false, false);
        const std::string vh = hex(gfx::vk::glslTextHash(vs)), fh = hex(gfx::vk::glslTextHash(fs));
        if (!writeText(dir + "/" + vh + ".vert.glsl", vs) || !writeText(dir + "/" + fh + ".frag.glsl", fs) ||
            !writeText(dir + "/" + vh + "-" + fh + ".pair", "")) {
            std::fprintf(stderr, "cannot write into %s\n", dir.c_str());
            return 1;
        }
        std::printf("%s-%s\n", vh.c_str(), fh.c_str());
    }
    return 0;
}
