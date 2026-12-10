// agent-mech stage 4, BA: separation for dense armies. Gives exactly the pushes of the generic loop in
// sysMovement (same candidates, same arithmetic; the sum of fixed-point terms does not depend on their order)
// but looks neighbours up in a one-cell grid over flat arrays instead of the 4-cell spatial hash with
// component lookups per pair.
#include "Internal.h"
#include "engine/spatial/DenseCellLists.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

void GameCore::mechSeparation(Simulation& sim, const std::vector<Fixed>& weight, const std::vector<uint8_t>& anchored, Fixed deadZone, size_t,
                               const std::function<void(Entity, Vec3)>& push) {
    World& w = sim.world();
    const MapGrid& g = state(sim).grid;
    const SpatialHash& hs = state(sim).hash;   // the generic loop's candidates: bucket of the position at insertion
    const Fixed dt = sim.dt();
    struct Body { Entity e; Vec3 pos; Fixed r; uint8_t layer; int bx, by; };
    std::vector<Body> bodies;
    w.each<Mobile, Unit, Transform>([&](Entity e, Mobile&, Unit& u, Transform& tr) {
        if (u.flags & kUnitOffMap) return;
        const UnitType& t = rules_.types[u.type];
        const auto bucket = hs.planarCell(tr.prevPos.x.floorInt(), tr.prevPos.z.floorInt());
        bodies.push_back({e, tr.pos, t.radius, t.layer, bucket.x, bucket.y});
    });
    if (bodies.empty()) return;
    Fixed maxR{};
    for (auto& b : bodies) maxR = fxMax(maxR, b.r);
    const int gw = std::max(1, g.w), gh = std::max(1, g.h);
    // SPATIUM one-cell grid: kept between calls and reset only at the cells used (a fresh map-sized array per call
    // was a memset of the whole map, twice per tick on big maps)
    thread_local spatial::DenseCellLists cells;
    cells.build(gw, gh, bodies.size(), [&](size_t i) {
        return spatial::DenseCellLists::clampedCell(bodies[i].pos.x.floorInt(), bodies[i].pos.z.floorInt(), gw, gh);
    });
    for (size_t i = 0; i < bodies.size(); ++i) {
        const Body& a = bodies[i];
        if (rules_.lanes.enabled && w.has<LaneWalker>(a.e)) continue;   // lane walkers keep strictly to their lane
        const Fixed reach = a.r + maxR;
        const auto window = cells.clampedRect((a.pos.x - reach).floorInt(), (a.pos.z - reach).floorInt(),
                                              (a.pos.x + reach).floorInt(), (a.pos.z + reach).floorInt());
        Vec3 acc{};
        bool any = false;
        const Fixed we = weight[a.e.index];
        const Fixed qr = a.r * 2 + kOne;   // the generic loop's query radius
        const auto candidateWindow = hs.planarWindow(a.pos.x.floorInt(), a.pos.z.floorInt(), qr.floorInt());
        cells.visit(window, [&](size_t j) {
            if (j == i) return;
            const Body& b = bodies[j];
            if (!candidateWindow.contains(b.bx, b.by)) return;
            if (!(b.layer & a.layer) && !((b.layer | a.layer) == (kLayerGround | kLayerSandOnly))) return;
            Vec3 d = flat(a.pos - b.pos);
            Fixed len = d.length();
            Fixed overlap = a.r + b.r - len - deadZone;
            if (overlap.raw <= 0) return;
            if (len.raw == 0) {
                d = (a.e.index < b.e.index) ? Vec3{kOne, Fixed{}, Fixed{}} : Vec3{-kOne, Fixed{}, Fixed{}};
                len = kOne;
            }
            Fixed wo = b.e.index < weight.size() ? weight[b.e.index] : kOne;
            Fixed share = wo / fxMax(we + wo, Fixed::fromRatio(1, 100));
            acc += d * (overlap * share / len);
            any = true;
        });
        if (any) {
            const UnitType& t = rules_.types[w.get<Unit>(a.e).type];
            Fixed len = acc.length();
            Fixed maxPush = anchored[a.e.index] ? Fixed::fromRatio(1, 100) : t.speed * dt / 2 + Fixed::fromRatio(1, 50);
            if (len > maxPush) acc = acc * (maxPush / len);
            push(a.e, acc);
        }
    }
}

} // namespace aiverse::game
