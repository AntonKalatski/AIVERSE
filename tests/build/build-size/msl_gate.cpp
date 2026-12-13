// engine/gfx/MetalShaderSource.h: Metal text is kept on Apple and in ordinary native builds, and replaced by an
// empty literal on web and in size-optimised non-Apple builds (AIVERSE_STRIP_FOREIGN_SHADERS).
#include "engine/gfx/MetalShaderSource.h"
#include <cstring>
#include <iostream>
static constexpr const char* kText = AIVERSE_MSL_SOURCE(R"MSL(#include <metal_stdlib>
kernel void k(uint i [[thread_position_in_grid]]) { (void)i, (void)0; }
)MSL" "// tail");
int main() {
#if defined(__EMSCRIPTEN__) || (defined(AIVERSE_STRIP_FOREIGN_SHADERS) && !defined(__APPLE__))
    const bool kept = false;
#else
    const bool kept = true;
#endif
    if (kept != (AIVERSE_MSL_SOURCE_KEPT == 1)) return 1;
    if (kept != (std::strlen(kText) > 0)) return 2;
    if (kept && !std::strstr(kText, "metal_stdlib")) return 3;
    std::cout << "PASS Metal shader text " << (kept ? "kept" : "dropped") << "\n";
}
