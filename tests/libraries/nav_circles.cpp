// NAV circles algorithm: shortest paths among circular obstacles (tangent visibility graph). Checks: no obstacle
// = straight line; one circle = analytic tangent + arc length; every route is feasible (straight steps clear of
// every grown circle, arcs on their circle and free of other circles); A* equals Dijkstra on random scenes;
// off-mesh links (teleport through a wall of circles, disabled link). Standalone (headers + Fixed.cpp, FixedMath.cpp).
#include "engine/nav/CircleNavigation.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>

using namespace aiverse;
using namespace aiverse::nav;

static int failures = 0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>30)std::exit(1);}}while(0)

namespace {
Fixed fx(int a, int b = 1) { return Fixed::fromRatio(a, b); }
struct Rng { uint64_t s; explicit Rng(uint64_t v) : s(v * 0x9e3779b97f4a7c15ull + 7) {} uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 11); } };
double D(Fixed f) { return f.toDouble(); }

bool feasible(const CircleNavigation& nav, const CircleRoute& r, Fixed skin) {
    const auto& cs = nav.circles();
    for (const auto& st : r.steps) {
        if (st.link != kCircleNone) continue;
        if (st.circle == kCircleNone) { if (!circle_detail::segmentClear(cs, st.from, st.to, skin)) return false; continue; }
        const auto& c = cs[st.circle];
        if (fxAbs((st.from - c.c).length() - c.r) > fx(1, 64) || fxAbs((st.to - c.c).length() - c.r) > fx(1, 64)) return false;
    }
    return true;
}
double geomLength(const CircleNavigation& nav, const CircleRoute& r) {
    double L = 0;
    for (const auto& st : r.steps) {
        if (st.link != kCircleNone) continue;
        if (st.circle == kCircleNone) { L += std::hypot(D(st.to.x) - D(st.from.x), D(st.to.y) - D(st.from.y)); continue; }
        const auto& c = nav.circles()[st.circle];
        double a0 = std::atan2(D(st.from.y) - D(c.c.y), D(st.from.x) - D(c.c.x)), a1 = std::atan2(D(st.to.y) - D(c.c.y), D(st.to.x) - D(c.c.x));
        double d = st.ccw ? a1 - a0 : a0 - a1;
        while (d < 0) d += 2 * std::numbers::pi;
        L += D(c.r) * d;
    }
    return L;
}

void basics() {
    CircleNavigation nav;
    CircleNavConfig cfg;
    CHECK(nav.build({}, cfg));
    auto r = nav.findPath({fx(0), fx(0)}, {fx(3), fx(4)});
    CHECK(r.reached && r.steps.size() == 1 && r.cost == 5 * 256);
    // one circle of radius 2 (+ agent 1/2) centred between the ends
    cfg.agentRadius = fx(1, 2);
    CHECK(nav.build({{{fx(0), fx(0)}, fx(2)}}, cfg));
    r = nav.findPath({fx(-6), fx(0)}, {fx(6), fx(0)});
    CHECK(r.reached && r.steps.size() == 3 && r.steps[1].circle == 0);
    const double R = 2.5, d = 6, t = std::sqrt(d * d - R * R), arc = R * (std::numbers::pi - 2 * std::acos(R / d));
    CHECK(std::fabs(r.cost / 256.0 - (2 * t + arc)) < 0.05);
    CHECK(std::fabs(geomLength(nav, r) - (2 * t + arc)) < 0.01);
    CHECK(feasible(nav, r, cfg.skin));
    // start inside an obstacle: no route
    CHECK(!nav.findPath({fx(0), fx(1)}, {fx(6), fx(0)}).reached);
    std::printf("circles basics PASS (cost %.4f analytic %.4f)\n", r.cost / 256.0, 2 * t + arc);
}

void randomScenes() {
    Rng rng(3);
    uint32_t routes = 0, arcs = 0, blocked = 0;
    for (int sc = 0; sc < 40; ++sc) {
        std::vector<NavCircle> cs;
        const int n = 4 + int(rng.next() % 20);
        for (int i = 0; i < n; ++i) cs.push_back({{Fixed::fromRaw(int64_t(rng.next() % (40 << 16))), Fixed::fromRaw(int64_t(rng.next() % (40 << 16)))}, Fixed::fromRaw(int64_t(16384 + rng.next() % (4 << 16)))});
        CircleNavigation nav;
        CircleNavConfig cfg; cfg.agentRadius = fx(1, 4);
        CHECK(nav.build(cs, cfg));
        for (int q = 0; q < 6; ++q) {
            const Vec2 a{Fixed::fromRaw(int64_t(rng.next() % (40 << 16))), Fixed::fromRaw(int64_t(rng.next() % (40 << 16)))};
            const Vec2 b{Fixed::fromRaw(int64_t(rng.next() % (40 << 16))), Fixed::fromRaw(int64_t(rng.next() % (40 << 16)))};
            const auto r = nav.findPath(a, b);
            // Dijkstra over the same graph
            const auto T = nav.tables({a, b});
            CircleGraph g; g.assemble(T);
            const uint32_t s = g.idOfSlot(T.freeBase()), t = g.idOfSlot(T.freeBase() + 1);
            if (s == kCircleNone || t == kCircleNone) { CHECK(!r.reached); ++blocked; continue; }
            const auto dj = findGraphDijkstra(g, s, t, 1u << 20);
            CHECK(dj.reached == r.reached);
            if (!r.reached) { ++blocked; continue; }
            CHECK(dj.cost == r.cost);
            CHECK(feasible(nav, r, cfg.skin));
            const double geo = geomLength(nav, r), straight = std::hypot(D(b.x) - D(a.x), D(b.y) - D(a.y));
            CHECK(geo + 1e-3 >= straight);
            CHECK(std::fabs(geo - r.cost / 256.0) < 0.02 * double(r.steps.size()) + 0.01);
            for (const auto& st : r.steps) arcs += st.circle != kCircleNone;
            ++routes;
        }
    }
    CHECK(routes > 150 && arcs > 50);
    std::printf("circles random scenes PASS (%u routes, %u arcs, %u blocked ends)\n", routes, arcs, blocked);
}

void links() {
    // a wall of touching circles across x = 0 from y = -20 to 20; a teleport through it
    std::vector<NavCircle> cs;
    for (int y = -20; y <= 20; y += 2) cs.push_back({{fx(0), fx(y)}, fx(3, 2)});
    CircleNavigation nav;
    CircleNavConfig cfg; cfg.agentRadius = fx(1, 4);
    std::vector<CircleLink> ls{{{fx(-3), fx(0)}, {fx(3), fx(0)}, fx(1), true, true}};
    CHECK(nav.build(cs, cfg, ls));
    const auto r = nav.findPath({fx(-8), fx(1)}, {fx(8), fx(-1)});
    CHECK(r.reached);
    uint32_t used = 0;
    for (const auto& st : r.steps) used += st.link == 0;
    CHECK(used == 1);
    CHECK(r.cost < 20 * 256);
    nav.setLinkEnabled(0, false);
    const auto around = nav.findPath({fx(-8), fx(1)}, {fx(8), fx(-1)});
    CHECK(around.reached && around.cost > 40 * 256);
    for (const auto& st : around.steps) CHECK(st.link == kCircleNone);
    // one-way link: back is around
    nav.setLinkEnabled(0, true);
    CHECK(nav.build(cs, cfg, {{{fx(-3), fx(0)}, {fx(3), fx(0)}, fx(1), false, true}}));
    const auto back = nav.findPath({fx(8), fx(-1)}, {fx(-8), fx(1)});
    CHECK(back.reached && back.cost > 40 * 256);
    std::printf("circles off-mesh links PASS (link %u, around %u)\n", r.cost, around.cost);
}
} // namespace

int main() {
    basics();
    randomScenes();
    links();
    if (failures) { std::fprintf(stderr, "nav_circles: %d failures\n", failures); return 1; }
    std::printf("nav_circles PASS\n");
    return 0;
}
