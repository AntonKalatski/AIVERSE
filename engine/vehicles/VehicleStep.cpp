// Shared vehicle runtime, independently linkable from queries and archive code.
#include "Vehicles.h"
#include "VehicleRace.h"
#include "engine/core/FixedMath.h"

namespace aiverse::vehicles {

namespace {
void pose(VehicleOccupant& o, Entity vehicle, const VehicleDrive& d) {
    o.vehicle = vehicle; o.type = d.type; o.position = d.controller.position; o.yaw = d.controller.yaw;
    o.speed = lm::vehicleForwardSpeed(d.controller); o.deck = d.deck;
}
} // namespace
// ================================================================= per tick

lm::VehicleInput ownPedals(VehicleHost& host, Entity e, const VehicleDrive& d) {
    lm::VehicleInput in;
    if (!d.driver.valid()) {   // nobody at the wheel: a host bot (traffic), the autopilot, else parked
        if (host.botPedals(e, d, in)) return in;
        if (d.autopilot) return d.pilot;
        return host.parked(e, d);
    }
    if (host.driverPedals(e, d, in)) return in;
    return host.parked(e, d);
}

namespace {
class Impacts final : public VehicleImpacts {
public:
    Impacts(World& w, VehicleHost& h, const DriveRules& r, const VehicleRace* race, Entity car) : w_(w), host_(h), r_(r), race_(race), car_(car) {}
    void apply(const VehicleSweep& s) override {
        const VehicleDrive* d = driveOf(w_, car_);
        const uint8_t player = d ? d->player : 0;
        struct Hurt { Entity e; Real dmg; Entity by; uint8_t owner; };
        std::vector<Hurt> hurt;
        for (const auto& h : s.hits) {
            if (h.kind == VehicleHit::Crash) {
                if (h.speed > r_.crashMinSpeed) hurt.push_back({h.victim, (h.speed - r_.crashMinSpeed) * r_.crashDamage, car_, player});
            } else if (h.speed > r_.runOverMinSpeed) hurt.push_back({h.victim, (h.speed - r_.runOverMinSpeed) * r_.runOverDamage, car_, player});
        }
        if (s.impact > r_.crashMinSpeed && (!race_ || race_->crashHurts(w_, car_)))   // racers: rules race.crashDamage
            hurt.push_back({car_, (s.impact - r_.crashMinSpeed) * r_.crashDamage, kNullEntity, 0});
        for (auto& h : hurt) if (h.dmg > Real{}) host_.damage(h.e, h.dmg, h.by, h.owner);
    }
private:
    World& w_;
    VehicleHost& host_;
    const DriveRules& r_;
    const VehicleRace* race_;
    Entity car_;
};
} // namespace

namespace {
// A suspended body still bouncing keeps the car awake (without suspension the slots are zero: the old rule).
bool bodySettled(const VehicleType& t, const lm::VehicleState& s) {
    if (t.def.kind != lm::VehicleKind::Wheeled || !t.def.wheeled.suspension.enabled()) return true;
    const auto b = lm::vehicleBody(s);
    return b.heaveRate == Real{} && b.pitchRate == Real{} && b.rollRate == Real{};
}
} // namespace

void stepVehicles(World& w, VehicleHost& host, const DriveRules& rules, uint32_t tick, Real dt,
                  std::span<const RacePedals> race, const VehicleRace* raceAdapter) {
    for (Entity e : vehicleEntities(w)) {
        VehicleDrive* d = driveOf(w, e);
        if (!d || !host.active(e, *d)) continue;
        const VehicleType* vt = rules.type(d->type);
        if (!vt) continue;
        // An empty parked vehicle at rest sleeps: no controller step, no sweep (a city has hundreds of them). Whatever
        // hits it gives it a velocity and that wakes it; getting in, the autopilot or a host bot wake it too.
        if (!d->driver.valid() && !d->autopilot && d->seats.occupants.empty() && d->controller.initialized &&
            d->controller.velocity == Vec3{} && d->controller.yawRate == Real{} && bodySettled(*vt, d->controller)) {
            lm::VehicleInput none;
            if (!host.botPedals(e, *d, none)) continue;
            d = driveOf(w, e);
            if (!d) continue;
        }
        const RacePedals* rp = nullptr;
        for (const auto& x : race) if (x.index == e.index) { rp = &x; break; }
        lm::VehicleInput in;
        if (rp && host.controllable(e, *d)) in = rp->input;   // a racer: the race session's pedals
        else in = ownPedals(host, e, *d);
        d = driveOf(w, e);
        if (!d) continue;
        const lm::VehicleContacts k = host.ground(e, *d);
        auto res = lm::stepVehicle(vt->def, d->controller, tick, dt, in, k);
        if (res) {
            Impacts impacts(w, host, rules, raceAdapter, e);
            host.sweep(e, *d, *res, impacts);
            d = driveOf(w, e);
            if (!d) continue;
            host.stepped(e, *d, *res);   // telemetry (brakes, skids, suspension) for the host's view / tools
        }
        host.placed(e, *d);
        if (d->driver.valid()) if (auto* o = w.tryGet<VehicleOccupant>(d->driver)) pose(*o, e, *d);
    }
}

} // namespace aiverse::vehicles
