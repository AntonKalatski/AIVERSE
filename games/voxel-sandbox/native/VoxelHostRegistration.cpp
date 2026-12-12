// Registers the voxel sandbox systems with the one game host (engine/game/HostSystems.h): a project whose rules
// have a "voxelGame" object runs its match on VoxelHost. Compiled into every program that links aiverse_game
// (CMakeLists.txt here), so the engine core never names the voxel game.
#include "engine/game/HostSystems.h"

namespace aiverse::voxelgame { std::shared_ptr<game::HostSystems> makeVoxelHost(); }

namespace {
const aiverse::game::HostSystemsRegistrar registrar{{
    "voxelGame",
    [](const aiverse::Json& rules, const aiverse::Json&) { return rules["voxelGame"].isObject(); },
    [] { return aiverse::voxelgame::makeVoxelHost(); }}};
}
