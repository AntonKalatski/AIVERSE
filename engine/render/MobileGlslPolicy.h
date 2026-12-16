#pragma once
#include "../gfx/Gfx.h"
#include "../gfx/GpuTier.h"
#include <algorithm>

namespace aiverse::render::detail {

// One decision for Renderer3D and standalone rendering passes.
inline bool mobileGlslBackend(const gfx::Device& dev) {
    const gfx::Backend b = dev.info().backend;
    // WebGPU on the web takes the WebGL2 tiers (16 fragment samplers, web budgets) unless its desktop tier is
    // on (docs/webgpu.md W6f: ?webgputier=desktop on an adapter that binds more than 16 textures per stage).
    return b == gfx::Backend::GLES3 || (b == gfx::Backend::WebGPU && dev.maxFragmentTextureSlots() <= 16) ||
           (b == gfx::Backend::Vulkan && gfx::isMobileGpu(dev.info().name));
}

// Long light marches can stall the device. Clamp only the current draw.
struct PhysicalSkyMobileLimit { bool godRays; int quality; };
inline PhysicalSkyMobileLimit physicalSkyMobileLimit(bool mobile, bool godRays, int quality) {
    return mobile ? PhysicalSkyMobileLimit{false, std::min(quality, 1)}
                  : PhysicalSkyMobileLimit{godRays, quality};
}

} // namespace aiverse::render::detail
