#pragma once
// volume-nav: navigation in free 3D space for flyers, ships, drones and swimmers. A bounded occupancy grid built from
// box obstacles (inflated by the agent radius), deterministic A* over 26 neighbours with integer costs (10/14/17),
// line-of-sight smoothing by a 3D grid walk, boids-style local avoidance (separation, alignment, cohesion, goal seek,
// obstacle push) and 3D formation slots rotated by the leader's yaw and pitch. Fixed math, ascending ids.
// The grid is static data owned by the caller; rebuild it (or the affected boxes) when obstacles change.
#include <engine/mechanics/PolicyCommon.h>
#include "engine/mechanics/world/SpatialWorld.h"
#include "engine/nav/VolumeNavigation.h"
#include "engine/nav/Flocking.h"
#include "engine/nav/Formations.h"
namespace aiverse::lib::bots {
using namespace aiverse::lib::mechanics;
// ---- The volume grid, line test and 26-neighbour A* moved to the NAV library (engine/nav/VolumeNavigation.h); the
// names stay available here.
using ::aiverse::nav::VolumeGrid;
using ::aiverse::nav::VolumeCell;
using ::aiverse::nav::kVolumeMaxCells;
using ::aiverse::nav::volumeCellOf;
using ::aiverse::nav::volumeCenter;
using ::aiverse::nav::volumeLineClear;
using ::aiverse::nav::VolumePath;
using ::aiverse::nav::findVolumePath;
// Build from obstacle boxes inflated by `radius`. Returns nullopt for invalid sizes.
inline std::optional<VolumeGrid> buildVolumeGrid(const world::Bounds& area,Real cell,Real radius,std::span<const world::Bounds> obstacles){
    if(!policyBounded(area.min)||!policyBounded(area.max))return std::nullopt;
    return ::aiverse::nav::buildVolumeGrid<world::Bounds>(area.min,area.max,cell,radius,obstacles);
}

// ---- Flocking and 3D formation slots moved to the NAV library (engine/nav/Flocking.h, engine/nav/Formations.h);
// the names stay available here.
using ::aiverse::nav::FlockConfig;
using ::aiverse::nav::FlockAgent;
using ::aiverse::nav::flockSteer;
using ::aiverse::nav::formationSlot3D;
}
