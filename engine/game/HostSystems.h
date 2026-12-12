#pragma once
// A set of systems that runs a whole match for GameCore (the one GameModule) when the project's data asks
// for it: actor systems on world-space maps (engine/actor), or systems a game's native module registers
// (games/<game>/native). GameCore owns one and hands every GameModule entry point to it (HostSystems.cpp).
// Not a GameModule: there is one host.
#include "../sim/Simulation.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::game {
class HostSystems {
public:
    virtual ~HostSystems() = default;
    virtual void setup(Simulation&, const Json& rules, const Json& map) = 0;
    virtual void applyCommand(Simulation&, const Command&) = 0;
    virtual void hashState(Simulation&, Hasher&) = 0;
    virtual bool serializeState(Simulation&, Archive&) = 0;
    virtual uint32_t minimumSaveVersion(const Simulation&) const { return 0; }
    virtual int result(Simulation&) = 0;
    virtual bool readyToStep(Simulation&) { return true; }
};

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
