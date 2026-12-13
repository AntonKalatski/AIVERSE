// NAV stage 2b: navigation-mesh generation from triangles (voxelization, filters, agent clearance,
// regions, contours, nav::Mesh) and tiled rebuild for dynamic obstacles and geometry edits.
// Checks: exact rasterization bounds against brute force, scene expectations (floors, stacked floors,
// slopes, low ceilings, buildings), paths through the generated mesh, incremental == fresh builds,
// contour invariants and agent classes. Standalone (headers + Fixed.cpp).
#include "tests/libraries/nav_generation_scenes.h"
#include <cstdio>
#include <cstdlib>

using namespace aiverse;
using namespace aiverse::nav;
using namespace aiverse::nav::genscene;

static int failures = 0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>30)std::exit(1);}}while(0)

namespace {
// walkable open span of column (x, z) nearest to voxel height y (kGenNone: none within 2)
uint32_t spanAt(const GenField& f, int x, int z, int y) {
    const uint32_t c = f.col(x, z);
    for (uint32_t k = 0; k < f.openCount(c); ++k) {
        const uint32_t s = f.slot(c, k);
        if (std::abs(int(f.oy(s)) - y) <= 2) return s;
    }
    return kGenNone;
}
bool walkableAt(const GenField& f, int x, int z, int y) { const uint32_t s = spanAt(f, x, z, y); return s != kGenNone && f.area(s) != kGenNullArea; }

void rasterBounds() {
    Rng r(7);
    uint32_t checked = 0;
    for (int it = 0; it < 4000; ++it) {
        GenVertex V[3];
        for (auto& v : V) v = {r.range(-40, 40), r.range(-30, 30), r.range(-40, 40)};
        if (it % 5 == 0) { V[1].x = V[0].x; V[1].z = V[0].z; }               // vertical triangles
        const int X0 = r.range(-20, 16), Z0 = r.range(-20, 16), S = 4;
        int lo, hi;
        const bool hit = gen_detail::triangleRange(V, X0, X0 + S, Z0, Z0 + S, lo, hi);
        // brute force: sample the square on a 1/8 lattice, barycentric height where covered
        bool any = false;
        int64_t bl = INT64_MAX, bh = INT64_MIN;
        const int64_t ax = V[0].x * 8, az = V[0].z * 8, bx = V[1].x * 8, bz = V[1].z * 8, cx = V[2].x * 8, cz = V[2].z * 8;
        const int64_t area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
        if (area != 0)
            for (int64_t pz = Z0 * 8; pz <= (Z0 + S) * 8; ++pz)
                for (int64_t px = X0 * 8; px <= (X0 + S) * 8; ++px) {
                    int64_t w0 = (cx - bx) * (pz - bz) - (cz - bz) * (px - bx);
                    int64_t w1 = (ax - cx) * (pz - cz) - (az - cz) * (px - cx);
                    int64_t w2 = (bx - ax) * (pz - az) - (bz - az) * (px - ax);
                    int64_t a = w0 + w1 + w2;
                    if (a < 0) { w0 = -w0; w1 = -w1; w2 = -w2; a = -a; }
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    const int64_t num = w0 * V[0].y + w1 * V[1].y + w2 * V[2].y;
                    bl = std::min(bl, gen_detail::floorDiv(num, a)); bh = std::max(bh, gen_detail::ceilDiv(num, a));
                    any = true;
                }
        if (any) { CHECK(hit); if (hit) { CHECK(lo <= bl); CHECK(hi >= bh); ++checked; } }
        if (hit) {   // the range never exceeds the triangle
            CHECK(lo >= std::min({V[0].y, V[1].y, V[2].y}) && hi <= std::max({V[0].y, V[1].y, V[2].y}));
        }
    }
    CHECK(checked > 500);
    std::printf("raster bounds PASS (%u sampled triangles)\n", checked);
}

void courtyardScene() {
    auto s = courtyard();
    NavMeshBuilder b;
    std::string err;
    CHECK(b.build(s.cfg, s.tris, s.areas, &err));
    if (!err.empty()) std::fprintf(stderr, "%s\n", err.c_str());
    const auto& f = b.field();
    // floor at y = 0 is voxel 4; exact height
    CHECK(walkableAt(f, 6, 40, 4));
    CHECK(f.oy(spanAt(f, 6, 40, 4)) == 4);
    // area patch
    CHECK(f.area(spanAt(f, 6, 6, 4)) == 2);
    // the building roof (y 3 = voxel 16) is walkable; its hollow inside too (surface voxelization, as Recast)
    // but no path reaches it from outside
    CHECK(walkableAt(f, 26, 30, 16));
    // platform top (1.5 = voxel 10) and the ramp
    CHECK(walkableAt(f, 58, 18, 10));
    CHECK(walkableAt(f, 44, 18, 6) || walkableAt(f, 44, 18, 7));
    // steep ramp (76 degrees) not walkable
    CHECK(!walkableAt(f, 71, 40, 12));
    // floor under the bridge (clearance 10 voxels) walkable, bridge top walkable; under the low ceiling not
    CHECK(walkableAt(f, 10, 60, 4));
    CHECK(walkableAt(f, 10, 60, 15));
    CHECK(!walkableAt(f, 60, 75, 4));
    // the wall at x = 10 touches columns 19 and 20; erosion (radius 1) removes column 18, 17 stays walkable
    CHECK(!walkableAt(f, 19, 30, 4));
    CHECK(!walkableAt(f, 18, 30, 4));
    CHECK(walkableAt(f, 17, 30, 4));
    // paths: floor to platform via the ramp
    Query qq; qq.yTolerance = Fixed::fromInt(1);
    std::vector<Vec3> path;
    const Vec3 a{Fixed::fromInt(3), Fixed{}, Fixed::fromInt(20)}, top{Fixed::fromInt(30), Fixed::fromRatio(3, 2), Fixed::fromInt(9)};
    CHECK(b.mesh().findPath(a, top, qq, path));
    // around the building
    const Vec3 w{Fixed::fromInt(8), Fixed{}, Fixed::fromInt(15)}, e{Fixed::fromInt(18), Fixed{}, Fixed::fromInt(15)};
    CHECK(b.mesh().findPath(w, e, qq, path));
    Fixed len;
    for (size_t i = 1; i < path.size(); ++i) len = len + (path[i] - path[i - 1]).xz().length();
    CHECK(len > Fixed::fromInt(11));
    const Vec3 inside{Fixed::fromInt(13), Fixed{}, Fixed::fromInt(15)};
    CHECK(!b.mesh().findPath(w, inside, qq, path));
    // dynamic obstacle blocking the ramp: the platform becomes unreachable, then reachable again
    const uint32_t id = b.addObstacle({{q(78), q(-4), q(16)}, {q(100), q(12), q(56)}, kGenNullArea});
    CHECK(b.update(&err));
    CHECK(b.telemetry().rasterColumns == 0);
    CHECK(b.telemetry().tiles < 25);
    CHECK(!b.mesh().findPath(a, top, qq, path));
    {   // fresh build with the obstacle as a static box
        auto areas = s.areas; areas.push_back({{q(78), q(-4), q(16)}, {q(100), q(12), q(56)}, kGenNullArea});
        NavMeshBuilder fresh; CHECK(fresh.build(s.cfg, s.tris, areas, &err));
        CHECK(fresh.digest() == b.digest());
    }
    CHECK(b.removeObstacle(id));
    CHECK(b.update(&err));
    CHECK(b.mesh().findPath(a, top, qq, path));
    {
        NavMeshBuilder fresh; CHECK(fresh.build(s.cfg, s.tris, s.areas, &err));
        CHECK(fresh.digest() == b.digest());
    }
    // geometry edit: remove the building (columns 20..32 x 20..40 plus the triangle touch margin)
    b.setTriangles(s.withoutBuilding, {19, 19, 33, 41});
    CHECK(b.update(&err));
    CHECK(walkableAt(b.field(), 26, 30, 4));
    {
        NavMeshBuilder fresh; CHECK(fresh.build(s.cfg, s.withoutBuilding, s.areas, &err));
        CHECK(fresh.digest() == b.digest());
    }
    // contours: loops closed, simplified vertices among raw ones, region and leader consistent
    const auto cs = b.contours();
    size_t raw = 0, simp = 0;
    for (const auto& c : cs) {
        CHECK(c.region != 0 && c.simplified.size() >= 2 && c.simplified.size() <= c.raw.size());
        raw += c.raw.size(); simp += c.simplified.size();
    }
    CHECK(cs.size() > 25 && simp < raw);
    std::printf("courtyard PASS (%zu rectangles, %zu contours, %zu -> %zu contour vertices)\n", b.mesh().rectCount(), cs.size(), raw, simp);
}

void randomUpdates() {
    auto s = courtyard(3);
    NavMeshBuilder b;
    std::string err;
    CHECK(b.build(s.cfg, s.tris, s.areas, &err));
    Rng r(11);
    std::vector<std::pair<uint32_t, GenBox>> live;
    uint32_t checks = 0;
    for (int it = 0; it < 24; ++it) {
        const int op = r.range(0, 2);
        auto randomBox = [&]() {
            const int x = r.range(0, 150), z = r.range(0, 150);
            return GenBox{{q(x), q(-4), q(z)}, {q(x + r.range(2, 16)), q(r.range(2, 40)), q(z + r.range(2, 16))}, uint8_t(r.range(0, 1) ? 0 : 3)};
        };
        if (op == 0 || live.empty()) { const GenBox bx = randomBox(); live.push_back({b.addObstacle(bx), bx}); }
        else if (op == 1) { auto& o = live[r.next() % live.size()]; o.second = randomBox(); CHECK(b.moveObstacle(o.first, o.second)); }
        else { const size_t i = r.next() % live.size(); CHECK(b.removeObstacle(live[i].first)); live.erase(live.begin() + long(i)); }
        CHECK(b.update(&err));
        if (it % 3 == 2) {
            auto areas = s.areas;
            for (auto& o : live) areas.push_back(o.second);
            NavMeshBuilder fresh; CHECK(fresh.build(s.cfg, s.tris, areas, &err));
            CHECK(fresh.digest() == b.digest());
            ++checks;
        }
    }
    std::printf("random obstacle updates PASS (%u fresh comparisons)\n", checks);
}

void agentClasses() {
    std::string err;
    size_t walk[3] = {};
    for (int r = 0; r < 3; ++r) {
        auto s = courtyard(1, r);
        NavMeshBuilder b; CHECK(b.build(s.cfg, s.tris, s.areas, &err));
        const auto& f = b.field();
        for (uint32_t c = 0; c < f.L.N(); ++c)
            for (uint32_t k = 0; k < f.openCount(c); ++k) walk[r] += f.area(f.slot(c, k)) != kGenNullArea;
    }
    CHECK(walk[0] > walk[1] && walk[1] > walk[2]);
    // a tall agent can no longer pass under the bridge
    auto s = courtyard();
    NavMeshBuilder tall; CHECK(tall.build(withAgent(s.cfg, {12, 2, 1}), s.tris, s.areas, &err));
    CHECK(!walkableAt(tall.field(), 10, 60, 4));
    // span budget
    auto small = s.cfg; small.maxSpans = 1;
    NavMeshBuilder over; CHECK(!over.build(small, s.tris, s.areas, &err)); CHECK(err.find("maxSpans") != std::string::npos);
    std::printf("agent classes PASS (walkable spans r0 %zu, r1 %zu, r2 %zu)\n", walk[0], walk[1], walk[2]);
}
} // namespace

int main() {
    rasterBounds();
    courtyardScene();
    randomUpdates();
    agentClasses();
    if (failures) { std::fprintf(stderr, "nav_generation: %d failures\n", failures); return 1; }
    std::printf("nav_generation PASS\n");
    return 0;
}
