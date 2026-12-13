// Volume navigation with off-mesh links: findVolumePath's cost equals a brute-force Dijkstra over the 26 steps and
// the enabled link edges; without links it is the moved code (golden nav_path_migration "volume").
#include "engine/nav/VolumeNavigation.h"
#include <cstdio>
#include <queue>
#include <string>

using namespace aiverse;
using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); } }
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };
int64_t stepCost(const VolumeGrid& g, VolumeCell c, int dx, int dy, int dz) {
    if (g.solid(c.x + dx, c.y + dy, c.z + dz)) return -1;
    const int axes = (dx != 0) + (dy != 0) + (dz != 0);
    if (axes > 1 && ((dx && g.solid(c.x + dx, c.y, c.z)) || (dy && g.solid(c.x, c.y + dy, c.z)) || (dz && g.solid(c.x, c.y, c.z + dz)))) return -1;
    return axes == 1 ? 10 : axes == 2 ? 14 : 17;
}
int64_t dijkstra(const VolumeGrid& g, const GridLinks* L, uint32_t s, uint32_t t) {
    std::vector<int64_t> d(g.blocked.size(), INT64_MAX);
    std::priority_queue<std::pair<int64_t, uint32_t>, std::vector<std::pair<int64_t, uint32_t>>, std::greater<>> q;
    d[s] = 0; q.push({0, s});
    while (!q.empty()) {
        auto [du, u] = q.top(); q.pop();
        if (du != d[u]) continue;
        if (u == t) return du;
        const VolumeCell c = volumeCellAt(g, u);
        for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy && !dz) continue;
            const int64_t w = stepCost(g, c, dx, dy, dz);
            if (w < 0) continue;
            const uint32_t v = uint32_t(g.index(c.x + dx, c.y + dy, c.z + dz));
            if (du + w < d[v]) { d[v] = du + w; q.push({d[v], v}); }
        }
        if (L) L->forOut(u, [&](uint32_t e) {
            const auto& x = L->edge(e);
            if (!L->enabled(e) || g.blocked[x.to]) return;
            if (du + x.cost < d[x.to]) { d[x.to] = du + x.cost; q.push({d[x.to], x.to}); }
        });
    }
    return -1;
}
} // namespace

int main() {
    size_t routes = 0, viaLink = 0;
    for (uint32_t sc = 0; sc < 6; ++sc) {
        Rng r{900 + sc};
        VolumeGrid g; g.nx = 12 + int32_t(sc); g.ny = 6 + int32_t(sc % 3); g.nz = 10; g.cell = Fixed::fromInt(1);
        g.blocked.assign(size_t(g.nx) * g.ny * g.nz, 0);
        for (auto& c : g.blocked) c = r.next() % 4 == 0;
        for (int32_t z = 0; z < g.nz; ++z) for (int32_t y = 0; y < g.ny; ++y) g.blocked[g.index(g.nx / 2, y, z)] = 1;   // a wall: only links cross it
        const uint32_t N = uint32_t(g.blocked.size());
        auto open = [&] { for (;;) { const uint32_t c = r.next() % N; if (!g.blocked[c]) return c; } };
        std::vector<GridLink> ls;
        for (int k = 0; k < 5; ++k) { GridLink l; l.from = open(); do l.to = open(); while (l.to == l.from); l.cost = 15 + r.next() % 50; l.bidirectional = k % 2; l.enabled = k != 4; ls.push_back(l); }
        GridLinks L(N, ls);
        for (int q = 0; q < 40; ++q) {
            const uint32_t s = open(), t = open();
            const auto p = findVolumePath(g, volumeCenter(g, volumeCellAt(g, s)), volumeCenter(g, volumeCellAt(g, t)), 1u << 30, true, &L);
            const int64_t want = dijkstra(g, &L, s, t);
            check(p.has_value(), "query answered");
            if (!p) continue;
            check(p->partial == (want < 0), "reachability " + std::to_string(sc) + "/" + std::to_string(q));
            if (want < 0) continue;
            int64_t cost = 0;
            for (size_t k = 1; k < p->cells.size(); ++k) {
                const VolumeCell a = volumeCellAt(g, p->cells[k - 1]), b = volumeCellAt(g, p->cells[k]);
                if (p->viaLink[k]) { cost += L.link(p->viaLink[k] - 1).cost; ++viaLink; check(L.link(p->viaLink[k] - 1).enabled, "only enabled links"); }
                else cost += stepCost(g, a, b.x - a.x, b.y - a.y, b.z - a.z);
            }
            check(cost == want, "optimal cost with links " + std::to_string(sc) + "/" + std::to_string(q));
            ++routes;
        }
    }
    check(viaLink > 0, "links used");
    if (failures) { std::printf("nav volume: %d failures\n", failures); return 1; }
    std::printf("nav volume PASS (%zu routes with links equal Dijkstra, %zu link steps)\n", routes, viaLink);
    return 0;
}
