// LIQUA surface rendering on Vulkan (CI / Linux: Mesa lavapipe; skips without a driver). PNGs go to argv[1].
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "liqua_render_fixture.h"
#include "engine/gfx/vulkan/Vulkan.h"

int main(int argc, char** argv) {
    std::string error;
    auto d = aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{}, &error);
    if (!d) { std::printf("SKIP Vulkan unavailable: %s\n", error.c_str()); return 77; }
    return aiverse::fluid::test::runLiquaRender(*d, argc > 1 ? argv[1] : ".", "vulkan");
}
