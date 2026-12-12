// AIVERSE XR · rig persistence (roadmap xr-ar, stage X3): XrRig is simulation state, so saves, replays,
// rollback snapshots and live edit carry it. Schema id "aiverse.xr.rig", version 1.
#pragma once

#include "engine/core/Archive.h"
#include "engine/sim/Simulation.h"
#include "engine/xr/XrRig.h"

namespace aiverse::xr {

inline void io(Archive& a, XrRig& r) {
    std::uint8_t mode = std::uint8_t(r.turnMode);
    a(r.moveSpeed, r.snapTurn, r.smoothTurnSpeed, mode, r.localUser);
    r.turnMode = mode <= std::uint8_t(XrTurnMode::Off) ? XrTurnMode(mode) : XrTurnMode::Snap;
}

inline void registerXrRigPersistence(Simulation& sim) {
    sim.registerPersistentComponent<XrRig>("aiverse.xr.rig", 1);
}

} // namespace aiverse::xr
