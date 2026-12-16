#pragma once
#include "engine/sim/HostSystems.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::game {

// Systems a game's native module adds. The engine core never names one: a kind says from the project's data
// whether it runs the match (wants) and creates the systems. Kinds are asked in registration order, after the
// actor systems of world-space maps; registering a name again replaces that kind.
struct HostSystemsKind {
    std::string name;
    std::function<bool(const Json& rules, const Json& map)> wants;
    std::function<std::shared_ptr<HostSystems>()> create;
};
void registerHostSystems(HostSystemsKind kind);
std::vector<std::string> hostSystemsNames();
// A game's native module registers its systems at static initialization:
//   namespace { const aiverse::game::HostSystemsRegistrar registrar{makeKind()}; }
struct HostSystemsRegistrar {
    explicit HostSystemsRegistrar(HostSystemsKind kind) { registerHostSystems(std::move(kind)); }
};
}
