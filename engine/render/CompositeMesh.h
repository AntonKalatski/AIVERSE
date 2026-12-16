#pragma once
#include <cstdint>

namespace aiverse::render::detail {
// Internal MeshObject packet bit. The owner submits the same geometry to
// drawCustom for main colour/depth. Keep the opaque proxy in shadow, planar
// reflection and other camera passes. Secondary camera replays have no
// matching custom callback and must receive a regular mesh packet.
inline constexpr uint32_t kCompositeMainView = 1u << 31;
}
