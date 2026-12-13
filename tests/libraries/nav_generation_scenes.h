#pragma once
// Scenes for the NAV stage 2b generation tests (CPU nav_generation and the GPU twins).
#include "engine/nav/NavMeshGeneration.h"
#include <vector>

namespace aiverse::nav::genscene {
inline Fixed q(int64_t quarters) { return Fixed::fromRatio(quarters, 4); }   // world units in quarters
inline void quad(std::vector<GenTriangle>& t, Vec3 a, Vec3 b, Vec3 c, Vec3 d, uint8_t area = 1) {
    t.push_back({a, b, c, area});
    t.push_back({a, c, d, area});
}
// Closed box (12 triangles), quarters.
inline void box(std::vector<GenTriangle>& t, int x0, int y0, int z0, int x1, int y1, int z1) {
    const Vec3 p[8] = {{q(x0), q(y0), q(z0)}, {q(x1), q(y0), q(z0)}, {q(x1), q(y0), q(z1)}, {q(x0), q(y0), q(z1)},
                       {q(x0), q(y1), q(z0)}, {q(x1), q(y1), q(z0)}, {q(x1), q(y1), q(z1)}, {q(x0), q(y1), q(z1)}};
    quad(t, p[0], p[3], p[2], p[1]); quad(t, p[4], p[5], p[6], p[7]);
    quad(t, p[0], p[1], p[5], p[4]); quad(t, p[1], p[2], p[6], p[5]);
    quad(t, p[2], p[3], p[7], p[6]); quad(t, p[3], p[0], p[4], p[7]);
}
struct Rng {
    uint64_t s; explicit Rng(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 7) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 11); }
    int32_t range(int32_t lo, int32_t hi) { return lo + int32_t(next() % uint32_t(hi - lo + 1)); }
};
// 40 x 40 world units (80 x 80 columns at cell 0.5, tile 16): floor, building, ramp to a platform, a steep
// ramp, a bridge with walkable floor under it, a low ceiling and debris.
struct Courtyard {
    GenConfig cfg;
    std::vector<GenTriangle> tris;
    std::vector<GenTriangle> withoutBuilding;
    std::vector<GenBox> areas;
};
inline Courtyard courtyard(uint64_t seed = 1, int32_t radius = 1) {
    Courtyard s;
    auto& c = s.cfg;
    c.originX = Fixed{}; c.originZ = Fixed{}; c.originY = Fixed::fromInt(-1);
    c.width = 80; c.depth = 80; c.cell = Fixed::fromRatio(1, 2); c.cellHeight = Fixed::fromRatio(1, 4); c.sub = 4; c.height = 64;
    c.agentHeight = 8; c.agentClimb = 2; c.agentRadius = radius; c.tile = 16; c.maxSpans = 8;
    std::vector<GenTriangle> building;
    box(building, 40, 0, 40, 64, 12, 80);                                  // building 10..16 x 10..20, 3 high
    auto& t = s.withoutBuilding;
    quad(t, {q(0), q(0), q(0)}, {q(0), q(0), q(160)}, {q(160), q(0), q(160)}, {q(160), q(0), q(0)});   // floor
    box(t, 96, 0, 16, 136, 6, 56);                                         // platform 24..34 x 4..14, 1.5 high
    quad(t, {q(80), q(0), q(24)}, {q(80), q(0), q(48)}, {q(96), q(6), q(48)}, {q(96), q(6), q(24)});   // ramp 20..24
    quad(t, {q(140), q(0), q(70)}, {q(140), q(0), q(90)}, {q(144), q(16), q(90)}, {q(144), q(16), q(70)});   // steep ramp
    box(t, 8, 10, 104, 32, 11, 144);                                       // bridge slab 2..8 x 26..36 at 2.5
    box(t, 100, 5, 144, 150, 6, 156);                                      // low ceiling 25..37.5 x 36..39 at 1.25
    Rng r(seed);
    for (int i = 0; i < 24; ++i) {                                         // debris
        const int x = r.range(8, 150), z = r.range(64, 140), h = r.range(1, 3);
        t.push_back({{q(x), q(0), q(z)}, {q(x + r.range(1, 4)), q(h), q(z + r.range(0, 3))}, {q(x + r.range(0, 3)), q(h - 1), q(z + r.range(1, 4))}, 1});
    }
    s.tris = t;
    s.tris.insert(s.tris.begin() + 1, building.begin(), building.end());
    s.areas.push_back({{q(4), q(-4), q(4)}, {q(30), q(4), q(30)}, 2});     // area 2 patch on the floor
    return s;
}
} // namespace aiverse::nav::genscene
