// NEREID map water level (2026-12-14): the rise of a game map's baked water (terrain water cells, the
// legacy water layout and its NEREID conversion) above its authored level, in metres - a spring flood, a
// tide, a dam break written by the game. NEREID owns the value; one writer per world (the game module that
// models the cause, e.g. a snow-melt surge), once per tick, before the frame is built. The game view reads it
// in sceneFromSim and raises the drawn water surfaces; terrain.water.floodMax bounds it and prepares the
// bank cells below the raised level (docs/game-format.md, terrain.water).
//
// Derived state, not persistent by itself: the writer keeps its own saved cause and rewrites the level
// every tick, so a load restores it on the next tick. The simulation's water cells (wading, naval layers)
// keep their baked extent; this is the level, not a flood-routing solver (NereidFloodRouting.h).
#pragma once
#include "engine/core/Fixed.h"
#include "engine/core/ECS.h"

namespace aiverse::lib::nereid {

struct MapWaterLevel {
    Real rise{};   // metres above the authored level (negative: a drop)
};

inline void setMapWaterRise(World& world, Real rise) {
    if (auto* level = world.resource<MapWaterLevel>()) { if (level->rise != rise) level->rise = rise; return; }
    world.setResource<MapWaterLevel>(MapWaterLevel{rise});
}

inline Real mapWaterRise(const World& world) {
    const auto* level = world.resourceConst<MapWaterLevel>();
    return level ? level->rise : Real{};
}

} // namespace aiverse::lib::nereid
