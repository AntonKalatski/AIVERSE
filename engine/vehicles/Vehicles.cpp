// Shared vehicle ECS queries, creation, seating and control helpers.
#include "Vehicles.h"
#include <algorithm>

namespace aiverse::vehicles {

// ================================================================= queries

std::vector<Entity> vehicleEntities(const World& w) {
    std::vector<Entity> out;
    w.eachExistingConst<VehicleDrive>([&](Entity e, const VehicleDrive&) { out.push_back(e); });
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.index < b.index; });
    return out;
}
VehicleDrive* driveOf(World& w, Entity e) { return w.tryGet<VehicleDrive>(e); }
const VehicleDrive* driveOf(const World& w, Entity e) { return w.tryGetConst<VehicleDrive>(e); }
Entity vehicleOf(const World& w, Entity driver) {
    const auto* o = w.tryGetConst<VehicleOccupant>(driver);
    return o ? o->vehicle : kNullEntity;
}
Fixed speedOf(const World& w, Entity e) {
    const VehicleDrive* d = driveOf(w, e);
    return d ? lm::vehicleForwardSpeed(d->controller) : Fixed{};
}
bool setAutopilot(World& w, Entity e, const lm::VehicleInput& input) {
    VehicleDrive* d = driveOf(w, e);
    if (!d || !lm::valid(input)) return false;
    d->autopilot = true;
    d->pilot = input;
    return true;
}
bool clearAutopilot(World& w, Entity e) {
    VehicleDrive* d = driveOf(w, e);
    if (!d) return false;
    d->autopilot = false;
    d->pilot = {};
    return true;
}
bool setLocked(World& w, Entity e, bool locked) {
    VehicleDrive* d = driveOf(w, e);
    if (!d) return false;
    d->locked = locked;
    return true;
}
bool isLocked(const World& w, Entity e) {
    const VehicleDrive* d = driveOf(w, e);
    return d && d->locked;
}
VehicleDrive& addVehicle(World& w, Entity e, const VehicleType& t, Vec3 position, Fixed yaw) {
    VehicleDrive d;
    d.type = t.type;
    d.controller = lm::makeVehicleState(t.def, position, yaw);
    return w.add<VehicleDrive>(e, std::move(d));
}
namespace {
void pose(VehicleOccupant& o, Entity vehicle, const VehicleDrive& d) {
    o.vehicle = vehicle; o.type = d.type; o.position = d.controller.position; o.yaw = d.controller.yaw;
    o.speed = lm::vehicleForwardSpeed(d.controller); o.deck = d.deck;
}
} // namespace
void seatDriver(World& w, Entity vehicle, VehicleDrive& d, Entity driver, uint8_t player, uint32_t doorUntil) {
    d.driver = driver;
    d.player = player;
    d.doorUntil = doorUntil;
    if (w.alive(driver)) {
        VehicleOccupant o;
        pose(o, vehicle, d);
        if (auto* old = w.tryGet<VehicleOccupant>(driver)) *old = o; else w.add<VehicleOccupant>(driver, o);
    }
}
void unseatDriver(World& w, VehicleDrive* d, Entity driver, uint32_t doorUntil) {
    if (d) { d->driver = kNullEntity; d->player = 0; d->doorUntil = doorUntil; }
    if (w.alive(driver)) w.remove<VehicleOccupant>(driver);
}
lm::VehicleInput stickPedals(const DriveRules& r, const lm::DriveScreenStick& s, const lm::VehicleState& car) {
    return lm::vehicleInputFromStick(r.controls == DriveControls::Tank ? lm::DriveStick::Tank : lm::DriveStick::Steer, s, car);
}

} // namespace aiverse::vehicles
