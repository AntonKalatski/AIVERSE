// aiverse_twin_bench (Vulkan): CPU reference vs GPU twin timings and parity. Exit 77 = no Vulkan device.
#include "TwinBenchReport.h"
#include "engine/gfx/vulkan/Vulkan.h"
int main(int argc, char** argv) {
    aiverse::twinbench::BenchArgs args;
    if (!aiverse::twinbench::parseArgs(argc, argv, args)) return 2;
    std::string error;
    auto d = aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{}, &error);
    if (!d) { std::printf("SKIP Vulkan unavailable: %s\n", error.c_str()); return 77; }
    auto cases = aiverse::twinbench::makeTwinBenchCases();
    return aiverse::twinbench::report(*d, aiverse::compute::runTwinBench(*d, cases, args.options), args);
}
