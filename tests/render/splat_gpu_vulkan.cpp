#include "splat_scene_fixture.h"
#include "engine/gfx/vulkan/Vulkan.h"
int aiverseMain(int, char**) {
    std::string error;
    auto d = aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{}, &error);
    if (!d) { std::cout << "SKIP Vulkan unavailable: " << error << '\n'; return 77; }
    const int rc = aiverse::render::splat::test::run(*d);
    if (rc) return rc;
    try { aiverse::render::splat::test::runScene(*d); }
    catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
    return 0;
}
