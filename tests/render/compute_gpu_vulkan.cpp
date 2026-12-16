#include "compute_gpu_fixture.h"
#include "engine/gfx/vulkan/Vulkan.h"
int main(int argc, char** argv) {
    std::string error;
    auto d=aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{},&error);
    if(!d){std::cout<<"SKIP Vulkan unavailable: "<<error<<'\n';return 77;}
    if(!aiverse::spatial::GpuFlatQuery::supported(*d))return 77;
    return aiverse::computegpu::test::run(*d, argc, argv);
}
