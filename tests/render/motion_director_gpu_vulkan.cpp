// Motion Director GPU twin on Vulkan (CI: Mesa lavapipe; SKIP 77 without a driver).
#include "motion_director_gpu_fixture.h"
#include "engine/gfx/vulkan/Vulkan.h"
namespace aiverse::platform { bool readContentFile(const std::string&, std::string& out) { out.clear(); return false; } }
int main() {
    std::string error;
    auto d = aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{}, &error);
    if (!d) { std::cout << "SKIP Vulkan unavailable: " << error << '\n'; return 77; }
    if (!aiverse::spatial::GpuFlatQuery::supported(*d)) return 77;
    return aiverse::computegpu::test::runMotionDirectorGpu(*d);
}
