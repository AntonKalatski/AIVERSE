#pragma once
#include "../sim/Simulation.h"

namespace aiverse::game {
// The local client may need the built-in policy, even for an authored map
// without explicit computer seats. Network/replay hosts have other contracts.
// Called only for a grid host using the built-in controller.
inline bool localMatchNeedsBuiltinComputer(const std::vector<PlayerInfo>& seats,
                                          const Json& map, int human, bool spectator,
                                          bool restoring, bool savedBots, bool fastForward) {
    if(restoring)return savedBots;
    if(fastForward)return true;
    for(const auto& seat:seats){
        const auto& authored=map["players"][size_t(seat.slot-1)];
        if(authored.has("controller") ? seat.controller==SeatController::Computer
                                      : (seat.slot!=human||spectator))
            return true;
    }
    return false;
}
}
