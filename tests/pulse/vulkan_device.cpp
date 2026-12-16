// Offscreen production Vulkan device, no window or swapchain required.
#include "device_timing.h"
#include "engine/gfx/vulkan/Vulkan.h"

int main(int argc, char** argv) {
    using namespace aiverse;
    auto device = gfx::createVulkanDevice({});
    if (!device) return pulse_test::fail("Vulkan device");
    const auto execution = device->info().executionKind;
    const char* kind = execution == gfx::GpuExecutionKind::Software ? "software" :
                       execution == gfx::GpuExecutionKind::Physical ? "physical" :
                       execution == gfx::GpuExecutionKind::Virtual ? "virtual" : "unknown";
    return pulse_test::run(*device, "vulkan", kind, argc, argv);
}
