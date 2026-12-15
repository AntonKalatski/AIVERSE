// agent-mech stage 4, BA: separation for dense armies. Gives exactly the pushes of the generic loop in
// sysMovement (same candidates, same arithmetic; the sum of fixed-point terms does not depend on their order)
// but looks neighbours up in a one-cell grid over flat arrays instead of the 4-cell spatial hash with
// component lookups per pair.
#include "Internal.h"
#include "engine/spatial/DenseCellLists.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

void GameCore::mechSeparation(Simulation& sim, const std::vector<Real>& weight, const std::vector<uint8_t>& anchored, Real deadZone, size_t,
                               const std::function<void(Entity, Vec3)>& push) {
    World& w = sim.world();
    const MapGrid& g = state(sim).grid;
    const SpatialHash& hs = state(sim).hash;   // the generic loop's candidates: bucket of the position at insertion
    const Real dt = sim.dt();
    struct Body { Entity e; Vec3 pos; Real r; uint8_t layer; int bx, by; };
    std::vector<Body> bodies;
    w.each<Mobile, Unit, Transform>([&](Entity e, Mobile&, Unit& u, Transform& tr) {
        if (u.flags & kUnitOffMap) return;
        const UnitType& t = rules_->types[u.type];
        const auto bucket = hs.planarCell(tr.prevPos.x.floorInt(), tr.prevPos.z.floorInt());
        bodies.push_back({e, tr.pos, t.radius, t.layer, bucket.x, bucket.y});
    });
    if (bodies.empty()) return;
    Real maxR{};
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
        if (rules_->lanes.enabled && w.has<LaneWalker>(a.e)) continue;   // lane walkers keep strictly to their lane
        const Real reach = a.r + maxR;
        const auto window = cells.clampedRect((a.pos.x - reach).floorInt(), (a.pos.z - reach).floorInt(),
                                              (a.pos.x + reach).floorInt(), (a.pos.z + reach).floorInt());
        Vec3 acc{};
        bool any = false;
        const Real we = weight[a.e.index];
        const Real qr = a.r * 2 + kOne;   // the generic loop's query radius
        const auto candidateWindow = hs.planarWindow(a.pos.x.floorInt(), a.pos.z.floorInt(), qr.floorInt());
        cells.visit(window, [&](size_t j) {
            if (j == i) return;
            const Body& b = bodies[j];
            if (!candidateWindow.contains(b.bx, b.by)) return;
            if (!(b.layer & a.layer) && !((b.layer | a.layer) == (kLayerGround | kLayerSandOnly))) return;
            Vec3 d = flat(a.pos - b.pos);
            Real len = d.length();
            Real overlap = a.r + b.r - len - deadZone;
            if (overlap <= Real{}) return;
            if (len == Real{}) {
                d = (a.e.index < b.e.index) ? Vec3{kOne, Real{}, Real{}} : Vec3{-kOne, Real{}, Real{}};
                len = kOne;
            }
            Real wo = b.e.index < weight.size() ? weight[b.e.index] : kOne;
            Real share = wo / fxMax(we + wo, Real::fromRatio(1, 100));
            acc += d * (overlap * share / len);
            any = true;
        });
        if (any) {
            const UnitType& t = rules_->types[w.get<Unit>(a.e).type];
            Real len = acc.length();
            Real maxPush = anchored[a.e.index] ? Real::fromRatio(1, 100) : t.speed * dt / 2 + Real::fromRatio(1, 50);
            if (len > maxPush) acc = acc * (maxPush / len);
            push(a.e, acc);
        }
    }
}

} // namespace aiverse::game
