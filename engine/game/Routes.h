// Runtime state of authored routes, row groups and the multiscreen view (Routes.cpp; data in RoutesData.h).
#pragma once
#include <cstdint>
#include <array>
#include <map>
#include <memory>
#include <vector>
#include "../core/ECS.h"
#include "RoutesData.h"

namespace aiverse::game {

// A group being sent along a route: spawns a row of up to
// `lines` units whenever the row in front has walked rowSpacing; the garrison pays per row.
struct SendGroup {
    uint32_t id = 0;
    Entity from = kNullEntity, to = kNullEntity;
    uint8_t owner = 0;
    int need = 0, spawned = 0;
    Real rowDist{};
    bool flying = false;
    uint8_t payer = 0;                      // 0: owner; else the garrison's owner pays (hypnotised send captured by the caster)
};

// Per walker on an authored route: the lane position without the offset, the
// random diagonal offset, and the end fade the offset and the view use.
struct RouteWalk {
    Vec3 base{};
    Real jitter{};
    Real alpha = Real::fromInt(1);
};

// Query for units walking routes / lanes.
struct WalkerQuery {
    Vec3 pos{};
    Real range{};                           // x radius
    Real aspect = Real::fromInt(1);        // z radius = range x aspect (isometric maps: 0.5)
    uint8_t owner = 0;                       // walkers hostile to this player are returned
    Real minFromEnds{};                     // skip walkers closer than this to either route end
    Vec3 facing{};                           // with sectorCos > -1: only walkers inside the forward sector
    Real sectorCos = Real::fromInt(-1);    // cos of the half angle (30 deg sector: cos 15 deg = 0.9659); -1 = all around
};

struct RouteState {
    bool active = false;                    // map routes / screen or rules lanes.groups: then saved and hashed
    std::vector<Entity> ends;               // 2 per route: current from / to garrison (re-resolved at the route ends)
    std::vector<int32_t> laneRoute;         // per GameState::lanes entry: the route it was built from
    std::vector<Real> laneScale;           // per lane: its length / length of line 0 (rows stay abreast)
    std::vector<uint8_t> laneFlying;        // per lane: 1 = a flying route
    std::vector<uint8_t> routeOpen;         // per route: no blocker alive and both ends present
    std::map<uint64_t, RouteWalk> walks;    // entity (packed) -> walker on a route
    std::vector<SendGroup> groups;          // open groups in creation order
    uint32_t signature = 0;                 // ends / blockers the lanes were built for
    Vec3 screenCenter{};                    // current screen center
};

// Authored routes and the multiscreen view of a match, read-only after setup (map "routes" / "screen"). The world
// resource RoutesConfig holds it only when the map has routes or a screen; routesData(w) gives an empty one otherwise.
struct RoutesData {
    std::vector<RouteDef> defs;                                  // map "routes"
    std::vector<std::vector<std::vector<Vec2>>> lines;          // per route: its sub-splines (buildRouteLines)
    std::vector<Vec3> anchors;                                   // 2 per route: the end positions (first / last control point)
    std::vector<std::vector<Entity>> blockers;                   // per route: entities that close it while alive
    std::vector<std::vector<std::pair<Entity, std::array<Real, 21>>>> coverage;   // per route: tower -> covered length per range step
    ScreenDef screen;                                            // map "screen"
};
struct RoutesConfig { std::shared_ptr<const RoutesData> data; };
inline const RoutesData& routesData(const World& w) {
    static const RoutesData kNone;
    const RoutesConfig* c = w.resourceConst<RoutesConfig>();
    return c && c->data ? *c->data : kNone;
}

} // namespace aiverse::game
