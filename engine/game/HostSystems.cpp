// GameCore picks the systems that run the whole match from the project's data (HostSystems.h).
// One host for every project; grid systems are not set up when one of these runs (docs/no-genre-split.md).
#include "GameCore.h"
#include <stdexcept>
#if defined(AIVERSE_GAME_NO_ACTOR_SYSTEMS)
namespace aiverse::actor { class ActorHost; }
#else
#include "../actor/ActorModule.h"
#endif
#if defined(AIVERSE_GAME_NO_VOXEL_SYSTEMS)
namespace aiverse::voxelgame { class VoxelHost; }
#else
#include "../voxel/VoxelGame.h"
#endif

namespace aiverse::game {
std::shared_ptr<HostSystems> GameCore::makeHostSystems(const Json& rules, const Json& map) {
    if (worldSpaceMap(map)) {
#if defined(AIVERSE_GAME_NO_ACTOR_SYSTEMS)
        throw std::runtime_error("World-space actor systems are not in this build; add actor-systems to packaging.engineModules");
#else
        return std::make_shared<actor::ActorHost>();
#endif
    }
    if (rules["voxelGame"].isObject()) {
#if defined(AIVERSE_GAME_NO_VOXEL_SYSTEMS)
        throw std::runtime_error("Voxel systems are not in this build; add voxel-systems to packaging.engineModules");
#else
        return std::make_shared<voxelgame::VoxelHost>();
#endif
    }
    return nullptr;
}
}

namespace aiverse::actor {
ActorHost* tryHost(Simulation& sim) {
#if defined(AIVERSE_GAME_NO_ACTOR_SYSTEMS)
    (void)sim;
    return nullptr;
#else
    auto* core = dynamic_cast<game::GameCore*>(&sim.module());
    return core ? dynamic_cast<ActorHost*>(core->systems()) : nullptr;
#endif
}
ActorHost& host(Simulation& sim) {
    if (auto* a = tryHost(sim)) return *a;
    throw std::logic_error("actor::host: the simulation does not run a world-space map");
}
const ActorHost& host(const Simulation& sim) { return host(const_cast<Simulation&>(sim)); }
}

namespace aiverse::voxelgame {
VoxelHost* tryHost(Simulation& sim) {
#if defined(AIVERSE_GAME_NO_VOXEL_SYSTEMS)
    (void)sim;
    return nullptr;
#else
    auto* core = dynamic_cast<game::GameCore*>(&sim.module());
    return core ? dynamic_cast<VoxelHost*>(core->systems()) : nullptr;
#endif
}
VoxelHost& host(Simulation& sim) {
    if (auto* v = tryHost(sim)) return *v;
    throw std::logic_error("voxelgame::host: the simulation does not run a voxel world");
}
}
