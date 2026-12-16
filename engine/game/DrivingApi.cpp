// The `driving` table of the scripting API (Driving.h, docs/driving.md): queries for mission scripts and the HUD.
#include "ScriptInternal.h"
#include "Internal.h"
#include "Driving.h"
#include "DirectControl.h"

namespace aiverse::game::script {

namespace {

bool unitArg(lua_State* L, Vm& vm, int idx, Entity& e) {
    World& w = vm.sim->world();
    return argEntity(L, idx, e) && w.alive(e) && w.has<Unit>(e) && w.has<Transform>(e);
}
const DrivingData* drivingOf(Vm& vm) { return vm.module && vm.sim ? drivingData(vm.sim->world()) : nullptr; }
// driving.car_of(player) -> the vehicle the player's hero drives, or nil
int dCarOf(lua_State* L, Vm& vm) {
    const DrivingData* d = drivingOf(vm);
    int64_t s;
    if (!argInt(L, vm, 1, s, "player")) return -1;
    Entity car = kNullEntity;
    if (d && s > 0 && s < 256 && directControlRules(vm.sim->world())) {
        const Entity hero = directControlHeroOf(*vm.sim, uint8_t(s));
        if (hero.valid()) car = drivingVehicleOf(*vm.sim, hero);
    }
    if (car.valid()) pushEntity(L, car); else lua_pushnil(L);
    return 1;
}
// driving.speed(vehicle) -> forward speed in m/s (0 for anything that is not a vehicle)
int dSpeed(lua_State* L, Vm& vm) {
    const DrivingData* d = drivingOf(vm);
    Entity e;
    if (!d || !unitArg(L, vm, 1, e)) { pushFx(L, Real{}); return 1; }
    pushFx(L, drivingSpeed(*vm.sim, e));
    return 1;
}
// driving.driver(vehicle) -> the hero at the wheel, or nil
int dDriver(lua_State* L, Vm& vm) {
    const DrivingData* d = drivingOf(vm);
    Entity e;
    const vehicles::VehicleDrive* c = d && unitArg(L, vm, 1, e) ? drivingCar(*vm.sim, e) : nullptr;
    if (c && c->driver.valid()) pushEntity(L, c->driver); else lua_pushnil(L);
    return 1;
}
int dIsVehicle(lua_State* L, Vm& vm) {
    const DrivingData* d = drivingOf(vm);
    Entity e;
    lua_pushboolean(L, d && unitArg(L, vm, 1, e) && drivingCar(*vm.sim, e) != nullptr);
    return 1;
}

} // namespace

void openDrivingApi(Vm& vm) {
    lua_State* L = vm.L;
    static const luaL_Reg queries[] = {
        {"car_of", bindQ<dCarOf>}, {"speed", bindQ<dSpeed>}, {"driver", bindQ<dDriver>}, {"is_vehicle", bindQ<dIsVehicle>}, {nullptr, nullptr}};
    luaL_newlib(L, queries);
    lua_setglobal(L, "driving");
}

} // namespace aiverse::game::script
