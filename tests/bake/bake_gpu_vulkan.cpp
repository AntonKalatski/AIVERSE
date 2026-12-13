#include "bake_gpu_fixture.h"
#include "engine/gfx/vulkan/Vulkan.h"
int main() {
    std::string error;
    auto d=aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{},&error);
    if(!d){std::cout<<"SKIP Vulkan unavailable: "<<error<<'\n';return 77;}
    
    return aiverse::computegpu::test::runLightBake(*d);
}
