// AIVERSE XR · rig, grab, teleport and panel persistence (roadmap xr-ar, stages X3-X6): XrRig, XrGrabbable, XrHeld, XrTeleporter and XrWorldPanel are scene state, so saves, replays,
// rollback snapshots and live edit carry it. Schema ids "aiverse.xr.rig", "aiverse.xr.grabbable", "aiverse.xr.held", "aiverse.xr.teleporter", "aiverse.xr.panel", version 1.
#pragma once

#include "engine/core/Archive.h"
#include "engine/sim/Simulation.h"
#include "engine/xr/XrGrab.h"
#include "engine/xr/XrRig.h"
#include "engine/xr/XrTeleport.h"
#include "engine/xr/XrWorldUi.h"

namespace aiverse::xr {

inline void io(Archive& a, XrRig& r) {
    std::uint8_t mode = std::uint8_t(r.turnMode);
    a(r.moveSpeed, r.snapTurn, r.smoothTurnSpeed, mode, r.localUser);
    r.turnMode = mode <= std::uint8_t(XrTurnMode::Off) ? XrTurnMode(mode) : XrTurnMode::Snap;
}

inline void io(Archive& a, XrRealQuat& q) { a(q.x, q.y, q.z, q.w); }
inline void io(Archive& a, XrGrabbable& g) {
    a(g.nearDistance, g.remoteDistance, g.maxHoldDistance, g.maxThrowSpeed, g.maxThrowSpin, g.allowRemote, g.twoHanded);
}
inline void io(Archive& a, XrHeld& h) { a(h.rig, h.hands, h.targetPosition, h.targetOrientation); }
inline void io(Archive& a, XrTeleporter& t) { a(t.maxDistance, t.cooldownSeconds, t.cooldownLeft); }
inline void io(Archive& a, XrWorldPanel& p) {
    a(p.width, p.height, p.pitch, p.pixelWidth, p.pixelHeight, p.density, p.ray, p.poke, p.document);
}

// Rig (X3), grabbable tuning and current holds (X4): a save or rollback snapshot restores who holds what.
inline void registerXrRigPersistence(Simulation& sim) {
    sim.registerPersistentComponent<XrRig>("aiverse.xr.rig", 1);
    sim.registerPersistentComponent<XrGrabbable>("aiverse.xr.grabbable", 1);
    sim.registerPersistentComponent<XrHeld>("aiverse.xr.held", 1);
    sim.registerPersistentComponent<XrTeleporter>("aiverse.xr.teleporter", 1);
    sim.registerPersistentComponent<XrWorldPanel>("aiverse.xr.panel", 1);
}

} // namespace aiverse::xr
