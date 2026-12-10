#pragma once
// aiverse_tests helpers of the mechanics tests (tests_mech.inc): commands, positions, hit points.
#include "UnitTests.h"
// from tests/tests_mech.inc
static inline Command mechCmd(uint8_t player, uint16_t type, std::vector<Entity> units, Entity target = kNullEntity, Vec3 point = {}, int64_t param = 0) {
    Command c; c.player = player; c.type = type; c.units = std::move(units); c.target = target; c.point = point; c.param = param;
    return c;
}
static inline bool near(Fixed a, Fixed b) { return (a - b).raw < 64 && (b - a).raw < 64; }   // within 0.001
static inline Vec3 at(int x, int z) { return {Fixed::fromInt(x), Fixed{}, Fixed::fromInt(z)}; }
static inline Fixed hpOf(Simulation& sim, Entity e) { return sim.world().alive(e) ? sim.world().get<game::Unit>(e).hp : Fixed{}; }
static inline Vec3 posOf(Simulation& sim, Entity e) { return sim.world().get<Transform>(e).pos; }
