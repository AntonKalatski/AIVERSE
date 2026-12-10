#include "spatium_gpu_fixture.h"
#include "engine/gfx/vulkan/Vulkan.h"
int aiverseMain(int,char**) {
    std::string error;
    auto d=aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{},&error);
    if(!d){std::cout<<"SKIP Vulkan unavailable: "<<error<<'\n';return 77;}
    if(!aiverse::spatial::GpuFlatQuery::supported(*d))return 77;
    return aiverse::spatial::test::run(*d);
}
