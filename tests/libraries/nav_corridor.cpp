// NAV stage 2c: path corridor following on the generated mesh (corners == findPath, move with wall slide,
// local correction, visibility shortcut, off-mesh links on the corridor), raycasts against the rectangle union,
// smoothing that stays on the mesh, and steering (corner direction, arrival, separation, acceleration limit).
// Standalone (headers + Fixed.cpp).
#include "engine/nav/PathCorridor.h"
#include "engine/nav/Steering.h"
#include "tests/libraries/nav_generation_scenes.h"
#include <cstdio>
#include <cstdlib>

using namespace aiverse;
using namespace aiverse::nav;
using namespace aiverse::nav::genscene;

static int failures = 0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>30)std::exit(1);}}while(0)

namespace {
Real fx(int num, int den = 1) { return Real::fromRatio(num, den); }
Vec3 at(int x4, int y4, int z4) { return {q(x4), q(y4), q(z4)}; }   // quarters

bool insideRect(const Mesh& m, uint32_t id, Vec2 p) {
    const auto b = m.rectBounds(id);
    // float build: a sample on a shared rectangle edge may round to either side of it
    const Real e = kDeterministicSimulation ? Real{} : realFromDouble(1e-9);
    return p.x >= b[0] - e && p.x <= b[2] + e && p.y >= b[1] - e && p.y <= b[3] + e;
}
bool corridorConsistent(const Mesh& m, const PathCorridor& c) {
    const auto& r = c.rects();
    const auto& v = c.via();
    if (r.empty() || v.size() != r.size() || v[0] != Mesh::kNone) return false;
    for (size_t i = 1; i < r.size(); ++i) {
        if (v[i] & kRouteViaLink) continue;
        const auto& ps = m.portals(r[i - 1]);
        if (v[i] >= ps.size() || m.idOf(ps[v[i]].tile, ps[v[i]].rect) != r[i]) return false;
    }
    return insideRect(m, r[0], c.position().xz());
}

// Follows the corridor with steering until the target (true) or maxTicks.
// anticipate: steer with two corners (Detour's turn anticipation); else straight at the first corner.
bool follow(const Mesh& m, PathCorridor& c, uint32_t maxTicks, uint32_t* ticksOut = nullptr, uint32_t* linksOut = nullptr, bool anticipate = false) {
    SteerAgent a;
    a.pos = c.position().xz();
    a.p.maxSpeed = fx(1, 4); a.p.maxAccel = fx(1, 4); a.p.slowRadius = fx(1);
    std::vector<CorridorCorner> cs;
    uint32_t links = 0;
    for (uint32_t t = 0; t < maxTicks; ++t) {
        if ((c.target() - c.position()).xz().length() < fx(1, 8)) { if (ticksOut) *ticksOut = t; if (linksOut) *linksOut = links; return true; }
        MeshLinkUse u;
        if (c.linkReady(m, fx(1, 4), u)) {
            auto tr = beginMeshLink(u, fx(1, 4));
            while (!tr.done()) stepMeshLink(tr);
            if (!c.completeLink(m)) return false;
            a.pos = c.position().xz(); a.vel = {};
            ++links;
            continue;
        }
        c.corners(m, fx(1, 2), cs, 3);
        if (cs.empty()) return false;
        if (cs.size() > 1) c.optimizeVisibility(m, cs[1].pos, fx(6));
        c.corners(m, fx(1, 2), cs, 3);
        a.corners = uint32_t(std::min<size_t>(anticipate ? 2 : 1, cs.size()));
        for (uint32_t k = 0; k < a.corners; ++k) a.corner[k] = cs[k].pos.xz();
        a.lastIsEnd = (cs[a.corners - 1].flags & kCornerEnd) != 0;
        a.p.slowRadius = (cs[a.corners - 1].flags & kCornerEnd) ? fx(1) : Real{};
        steerIntegrate(a, steerDesired(a), fx(1));
        if (!c.movePosition(m, {a.pos.x, c.position().y, a.pos.y})) return false;
        if (!corridorConsistent(m, c)) return false;
        a.pos = c.position().xz();
    }
    return false;
}

void corridorBasics(NavMeshBuilder& b) {
    const Mesh& m = b.mesh();
    Query qy; qy.yTolerance = fx(1);
    const Vec3 a = at(12, 0, 80), goal = at(140, 0, 30);
    PathCorridor c;
    CHECK(c.plan(m, a, goal, qy));
    CHECK(corridorConsistent(m, c));
    std::vector<Vec3> path;
    std::vector<uint32_t> cor;
    CHECK(m.findPath(a, goal, qy, path, &cor));
    CHECK(cor == c.rects());
    std::vector<CorridorCorner> cs;
    c.corners(m, qy.margin, cs, 64, Real{});
    CHECK(cs.size() + 1 == path.size());
    for (size_t i = 0; i < cs.size() && i + 1 < path.size(); ++i) CHECK(cs[i].pos == path[i + 1]);
    CHECK(!cs.empty() && (cs.back().flags & kCornerEnd));
    uint32_t ticks = 0;
    CHECK(follow(m, c, 2000, &ticks));
    // local correction: shove the agent sideways into a rectangle off the corridor; the corridor follows
    PathCorridor d;
    CHECK(d.plan(m, at(12, 0, 120), at(150, 0, 120), qy));
    CHECK(d.movePosition(m, at(12, 0, 100)));
    CHECK(corridorConsistent(m, d));
    CHECK(follow(m, d, 2000));
    // walls stop the move: west into the building wall (x 10..16) from outside, sliding keeps z
    PathCorridor w;
    CHECK(w.plan(m, at(76, 0, 60), at(76, 0, 30), qy));
    CHECK(w.movePosition(m, at(48, 0, 62)));
    CHECK(w.position().x >= q(64) && w.position().x < q(76));
    CHECK(w.position().z == q(62));
    CHECK(corridorConsistent(m, w));
    // a rebuild invalidates the corridor
    PathCorridor v; CHECK(v.plan(m, a, goal, qy)); CHECK(v.valid(m));
    const uint32_t id = b.addObstacle({at(120, -4, 120), at(130, 12, 130), kGenNullArea});
    CHECK(b.update());
    CHECK(!v.valid(b.mesh()));
    CHECK(b.removeObstacle(id)); CHECK(b.update());
    std::printf("corridor following PASS (%zu corners, %u ticks to the goal)\n", cs.size(), ticks);
}

void corridorLinks(NavMeshBuilder& b) {
    // block the ramp; a ladder link from the floor to the platform top
    const uint32_t id = b.addObstacle({at(78, -4, 16), at(100, 12, 56), kGenNullArea});
    CHECK(b.update());
    Mesh& m = b.mesh();
    Query qy; qy.yTolerance = fx(1);
    const Vec3 top = at(120, 6, 36), start = at(12, 0, 30);
    PathCorridor c;
    CHECK(!c.plan(m, start, top, qy));
    m.setLinks({{at(92, 0, 70), at(104, 6, 50), fx(2), true, true, 0, 7}});
    CHECK(c.plan(m, start, top, qy));
    CHECK(c.legEnd() < c.rects().size());
    std::vector<CorridorCorner> cs;
    c.corners(m, qy.margin, cs, 64);
    CHECK(!cs.empty() && (cs.back().flags & kCornerLink) && cs.back().link == 0);
    uint32_t links = 0;
    CHECK(follow(m, c, 3000, nullptr, &links));
    CHECK(links == 1);
    // back down over the same (two-way) link
    PathCorridor r;
    CHECK(r.plan(m, top, start, qy));
    links = 0;
    CHECK(follow(m, r, 3000, nullptr, &links));
    CHECK(links == 1);
    m.setLinks({});
    CHECK(b.removeObstacle(id)); CHECK(b.update());
    std::printf("corridor off-mesh links PASS\n");
}

void raycasts(const Mesh& m) {
    Rng r(5);
    Query qy; qy.yTolerance = fx(1);
    uint32_t reached = 0, blocked = 0;
    for (int it = 0; it < 3000; ++it) {
        const auto ax = r.range(4, 156), az = r.range(4, 156);   // one draw order on every compiler
        const Vec3 a = at(ax, 0, az);
        auto s = m.locate(a, fx(1));
        if (!s) continue;
        const Vec2 bpt{q(r.range(0, 160)), q(r.range(0, 160))};
        std::vector<uint32_t> vis, via;
        const auto h = m.raycast(*s, a.xz(), bpt, &vis, &via);
        // every sample up to the hit lies in a visited rectangle; visited rectangles chain through portals
        const Real tEnd = h.reached ? fx(1) : h.t;
        for (int k = 0; k <= 32; ++k) {
            const Real t = tEnd * fx(k, 32);
            const Vec2 p{a.x + (bpt.x - a.x) * t, a.z + (bpt.y - a.z) * t};
            bool in = false;
            for (uint32_t id : vis) in = in || insideRect(m, id, p);
            CHECK(in);
        }
        for (size_t i = 1; i < vis.size(); ++i) { const auto& ps = m.portals(vis[i - 1]); CHECK(m.idOf(ps[via[i]].tile, ps[via[i]].rect) == vis[i]); }
        (h.reached ? reached : blocked)++;
        // smoothing a two-segment path keeps it on the mesh
        if (h.reached) {
            const Vec2 mid = bpt;
            auto e = m.locate({mid.x, a.y, mid.y}, fx(1));
            if (!e) continue;
            const Vec2 c{q(r.range(4, 156)), q(r.range(4, 156))};
            if (!m.raycast(*e, mid, c).reached) continue;
            const auto sm = smoothPath(m, *s, {a.xz(), mid, c}, 3);
            CHECK(sm.front() == a.xz() && sm.back() == c);
            uint32_t rect = *s;
            for (size_t i = 1; i < sm.size(); ++i) { const auto hh = m.raycast(rect, sm[i - 1], sm[i]); CHECK(hh.reached); rect = hh.rect; }
            Real l0 = (mid - a.xz()).length() + (c - mid).length(), l1;
            for (size_t i = 1; i < sm.size(); ++i) l1 = l1 + (sm[i] - sm[i - 1]).length();
            CHECK(l1 <= l0 + fx(1, 100));
        }
    }
    CHECK(reached > 300 && blocked > 300);
    std::printf("raycasts + smoothing PASS (%u reached, %u blocked)\n", reached, blocked);
}

void steering() {
    std::vector<SteerAgent> ag(2);
    for (auto& a : ag) { a.p.maxSpeed = fx(1); a.p.maxAccel = fx(4); a.p.slowRadius = fx(2); a.p.separationDist = fx(2); a.p.separationWeight = fx(2); }
    ag[0].pos = {fx(0), fx(0)}; ag[1].pos = {fx(1, 2), fx(0)};
    for (auto& a : ag) { a.corners = 1; a.corner[0] = {fx(10), fx(0)}; a.lastIsEnd = true; }
    std::vector<uint32_t> first{0, 1, 2}, list{1, 0};
    steerAgents(ag, first, list, fx(1, 10));
    CHECK(ag[0].vel.x < ag[1].vel.x);              // separation: the one behind is held back
    // arrival: speed scales down inside slowRadius, the acceleration limit holds
    SteerAgent s; s.p.maxSpeed = fx(2); s.p.maxAccel = fx(1); s.p.slowRadius = fx(4);
    s.corners = 1; s.corner[0] = {fx(1), fx(0)}; s.lastIsEnd = true;
    const Vec2 d = steerDesired(s);
    CHECK(d.x == fx(2) * (fx(1) / fx(4)));
    steerIntegrate(s, d, fx(1, 10));
    CHECK(s.vel.length() <= fx(1, 10) + fromQ16(2));
    // two corners bend the direction toward the second
    SteerAgent t; t.corners = 2; t.corner[0] = {fx(2), fx(0)}; t.corner[1] = {fx(2), fx(2)};
    const Vec2 dir = steerCornerDirection(t);
    CHECK(dir.x > Real{} && dir.y < Real{});    // Detour: dir0 - dir1 * len0 / 2 swings outward before the turn
    std::printf("steering PASS\n");
}
} // namespace

int main() {
    auto s = courtyard(1, 1);
    NavMeshBuilder b;
    std::string err;
    if (!b.build(s.cfg, s.tris, s.areas, &err)) { std::fprintf(stderr, "build: %s\n", err.c_str()); return 1; }
    corridorBasics(b);
    corridorLinks(b);
    raycasts(b.mesh());
    steering();
    if (failures) { std::fprintf(stderr, "nav_corridor: %d failures\n", failures); return 1; }
    std::printf("nav_corridor PASS\n");
    return 0;
}
