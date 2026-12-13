// Runtime CPU/GPU switch of the game's ORCA solve on OpenGL ES 3.1: checksums must not depend on the path. Exit 77 = skip.
#include "GameOrcaGpuCheck.h"
#include "apps/twinbench/GlesHeadless.h"
#include "engine/gfx/Gfx.h"
int main() {
    aiverse::twinbench::Context context;
    if (!aiverse::twinbench::gles31Ready(context)) return 77;
    auto d = aiverse::gfx::createGLDevice(aiverse::gfx::Backend::GLES3);
    if (!d) return 1;
    return aiverse::compute_check::runGameOrcaGpuCheck(*d, "GLES", [] {   // a second device on the same context
        return aiverse::gfx::createGLDevice(aiverse::gfx::Backend::GLES3);
    });
}
