// Shared vehicle hash/archive contract; no dependency on the simulation step or rules parser.
#include "Vehicles.h"
#include "engine/core/Archive.h"
#include "engine/core/Hash.h"
#include "engine/mechanics/VehiclePersistence.h"

namespace aiverse::vehicles {

// ================================================================= hash and save

void hashVehicles(const World& w, Hasher& h, bool decks) {
    const auto list = vehicleEntities(w);
    h.u32(uint32_t(list.size()));
    for (Entity e : list) {
        const VehicleDrive& c = *driveOf(w, e);
        const auto& s = c.controller;
        h.u64(e.packed()); h.u64(c.driver.packed()); h.u32(c.player); h.u32(c.doorUntil);
        if (decks) h.i32(c.deck);   // maps without decks keep their checksums
        h.v3(s.position); h.v3(s.velocity);
        for (Fixed f : {s.yaw, s.yawRate, s.pitch, s.roll, s.steer, s.rpm, s.airspeed, s.sink, s.longAccel, s.trackLeft, s.trackRight}) h.fx(f);
        h.i32(s.gear); h.u32(s.shiftUntil); h.u32(s.slipMask); h.u32(s.lastTick);
        h.u32(uint32_t(s.grounded) | uint32_t(s.drifting) << 1 | uint32_t(s.stalled) << 2 | uint32_t(s.initialized) << 3 | uint32_t(c.autopilot) << 4 | uint32_t(c.locked) << 5);
        for (Fixed f : {c.pilot.throttle, c.pilot.brake, c.pilot.steer}) h.fx(f);
        h.u32(uint32_t(c.pilot.handbrake) | uint32_t(c.pilot.shiftUp) << 1 | uint32_t(c.pilot.shiftDown) << 2);
        if (c.seats.initialized || !c.seats.occupants.empty()) lm::hashVehicle(h, c.seats);   // seat lists only
    }
}

void io(Archive& a, VehicleDrive& c) {
    a(c.type);
    lm::io(a, c.controller);
    a(c.driver, c.player, c.doorUntil, c.locked, c.deck, c.autopilot);
    a(c.pilot.throttle, c.pilot.brake, c.pilot.steer, c.pilot.pitch, c.pilot.roll, c.pilot.yaw, c.pilot.handbrake, c.pilot.shiftUp, c.pilot.shiftDown);
    lm::io(a, c.seats);
}

bool valid(const VehicleDrive& d) {
    return lm::valid(d.controller) && lm::valid(d.seats) && lm::valid(d.pilot) && d.deck >= -1;
}

void io(Archive& a, VehicleOccupant& o) { a(o.vehicle, o.type, o.position, o.yaw, o.speed, o.deck); }

} // namespace aiverse::vehicles
