// Sparse 3D flow fields (NAV stage 3b): the integration field equals a brute-force reverse Dijkstra over the dense
// equivalent (forward 26-neighbour steps, no corner cutting, region bricks as walls, enabled link edges); following the
// direction codes from every reached voxel reaches a goal with cost == value; update() equals a fresh build; a huge
// sparse volume stays fast and memory-bounded.
#include "engine/nav/SparseVolumeFlowField.h"
#include <chrono>
#include <functional>
#include <cstdio>
#include <queue>
#include <set>
#include <string>

using namespace aiverse;
using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; if (failures < 40) std::printf("FAIL %s\n", what.c_str()); } }
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };

// Dense oracle: `wall(x, y, z)` = solid or outside the region.
struct Oracle {
    const VolumeGrid& g;
    std::function<bool(int, int, int)> allowedBrick;   // brick key allowed
    bool wall(int x, int y, int z) const { return g.solid(x, y, z) || !allowedBrick(x >> 3, y >> 3, z >> 3); }
    // forward step cost c -> c + d, or -1
    int step(int x, int y, int z, int dx, int dy, int dz) const {
        if (wall(x + dx, y + dy, z + dz)) return -1;
        const int axes = (dx != 0) + (dy != 0) + (dz != 0);
        if (axes > 1 && ((dx && wall(x + dx, y, z)) || (dy && wall(x, y + dy, z)) || (dz && wall(x, y, z + dz)))) return -1;
        return axes == 1 ? 10 : axes == 2 ? 14 : 17;
    }
    // value[i] = cheapest forward walk i -> goal; links over voxel table (node -> dense index)
    std::vector<int64_t> field(const std::vector<NavVoxel>& goals, const GridLinks* L, const std::vector<NavVoxel>& linkVox) const {
        const std::size_t N = g.blocked.size();
        std::vector<std::vector<std::pair<uint32_t, int64_t>>> rev(N);   // rev[u] = (v, cost) for v -> u
        for (int z = 0; z < g.nz; ++z) for (int y = 0; y < g.ny; ++y) for (int x = 0; x < g.nx; ++x) {
            if (wall(x, y, z)) continue;
            for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy && !dz) continue;
                const int c = step(x, y, z, dx, dy, dz);
                if (c > 0) rev[g.index(x + dx, y + dy, z + dz)].push_back({uint32_t(g.index(x, y, z)), c});
            }
        }
        if (L) for (const auto& e : L->edges()) {
            if (!L->link(e.link).enabled) continue;
            const NavVoxel f = linkVox[e.from], t = linkVox[e.to];
            if (wall(f[0], f[1], f[2]) || wall(t[0], t[1], t[2])) continue;
            rev[g.index(t[0], t[1], t[2])].push_back({uint32_t(g.index(f[0], f[1], f[2])), int64_t(e.cost)});
        }
        std::vector<int64_t> d(N, INT64_MAX);
        std::priority_queue<std::pair<int64_t, uint32_t>, std::vector<std::pair<int64_t, uint32_t>>, std::greater<>> q;
        for (const auto& s : goals) if (g.inside(s[0], s[1], s[2]) && !wall(s[0], s[1], s[2])) { const uint32_t i = uint32_t(g.index(s[0], s[1], s[2])); d[i] = 0; q.push({0, i}); }
        while (!q.empty()) {
            auto [du, u] = q.top(); q.pop();
            if (du != d[u]) continue;
            for (auto [v, c] : rev[u]) if (du + c < d[v]) { d[v] = du + c; q.push({d[v], v}); }
        }
        return d;
    }
};

VolumeGrid randomGrid(Rng& r, int nx, int ny, int nz, int wallPct) {
    VolumeGrid g;
    g.nx = nx; g.ny = ny; g.nz = nz;
    g.cell = Fixed::fromRatio(3, 2);
    g.origin = {Fixed::fromRatio(-7, 3), Fixed::fromInt(2), Fixed::fromRatio(5, 4)};
    g.blocked.assign(std::size_t(nx) * ny * nz, 0);
    for (auto& c : g.blocked) c = int(r.next() % 100) < wallPct;
    // a wall slab with a few holes to force detours
    for (int z = 0; z < nz; ++z) for (int y = 0; y < ny; ++y) if (r.next() % 12) g.blocked[g.index(nx / 2, y, z)] = 1;
    return g;
}
NavVoxel openVoxel(Rng& r, const VolumeGrid& g) {
    for (;;) { NavVoxel v{int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz))}; if (!g.solid(v[0], v[1], v[2])) return v; }
}

// Field == oracle on every voxel; directions descend exactly; walking reaches a goal with cost == value.
void compareField(const SparseVolumeFlowField& f, const Oracle& o, const std::vector<int64_t>& want, const GridLinks* L,
                  const std::vector<NavVoxel>& linkVox, const std::string& at, std::size_t& reached, std::size_t& linkMoves) {
    const VolumeGrid& g = o.g;
    for (int z = 0; z < g.nz; ++z) for (int y = 0; y < g.ny; ++y) for (int x = 0; x < g.nx; ++x) {
        const int64_t w = want[g.index(x, y, z)];
        const uint32_t got = f.value({x, y, z});
        if (w == INT64_MAX ? got != kSparseFlowInfinity : int64_t(got) != w) {
            check(false, at + " value at " + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z) + " got " + std::to_string(got) +
                         " want " + std::to_string(w));
            return;
        }
        if (w == INT64_MAX) { check(f.direction({x, y, z}) == kSparseFlowNone, at + " dir of unreached"); continue; }
        ++reached;
        if (w == 0) { check(f.direction({x, y, z}) == kSparseFlowNone, at + " dir of goal"); continue; }
        // one move: legal and exactly downhill
        const uint32_t d = f.direction({x, y, z});
        int64_t cost = -1;
        NavVoxel n{};
        if (d < kSparseFlowLink) {
            const auto& s = kSparseFlowSteps[d];
            cost = o.step(x, y, z, s.dx, s.dy, s.dz);
            n = {x + s.dx, y + s.dy, z + s.dz};
        } else if (L && d != kSparseFlowNone) {
            const auto& e = L->edge(d - kSparseFlowLink);
            if (L->link(e.link).enabled && linkVox[e.from] == NavVoxel{x, y, z}) { cost = e.cost; n = linkVox[e.to]; ++linkMoves; }
        }
        if (cost < 0 || int64_t(f.value(n)) + cost != w) { check(false, at + " descent at " + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z)); return; }
        // tie break: no earlier step is as good
        for (uint32_t k = 0; k < 26 && k < d; ++k) {
            const auto& s = kSparseFlowSteps[k];
            const int c = o.step(x, y, z, s.dx, s.dy, s.dz);
            if (c < 0) continue;
            const uint32_t vn = f.value({x + s.dx, y + s.dy, z + s.dz});
            if (vn != kSparseFlowInfinity && int64_t(vn) + c <= w) { check(false, at + " tie break"); return; }
        }
    }
}
// Walk from `v` along the codes; returns the summed cost or -1.
int64_t walk(const SparseVolumeFlowField& f, const Oracle& o, const GridLinks* L, NavVoxel v) {
    int64_t total = 0;
    for (int guard = 0; guard < 100000; ++guard) {
        if (f.value(v) == 0) return total;
        const uint32_t d = f.direction(v);
        if (d == kSparseFlowNone) return -1;
        if (d < kSparseFlowLink) {
            const auto& s = kSparseFlowSteps[d];
            const int c = o.step(v[0], v[1], v[2], s.dx, s.dy, s.dz);
            if (c < 0) return -1;
            total += c;
        } else {
            total += L->edge(d - kSparseFlowLink).cost;
        }
        v = *f.next(v);
    }
    return -1;
}

void testDense() {
    std::size_t reached = 0, walks = 0, linkMoves = 0, scenes = 0;
    for (uint32_t sc = 0; sc < 10; ++sc) {
        Rng r{1000 + sc};
        const VolumeGrid g = randomGrid(r, 9 + int(sc * 3) % 20, 7 + int(sc % 4) * 3, 10 + int(sc * 5) % 13, 10 + int(sc % 3) * 7);
        const SparseNavVolume vol = sparseNavFromGrid(g);
        std::vector<NavVoxel> goals;
        for (uint32_t k = 0; k < 1 + sc % 3; ++k) goals.push_back(openVoxel(r, g));
        // links over a voxel table (every other scene)
        std::vector<NavVoxel> lv;
        std::vector<GridLink> ls;
        if (sc % 2) {
            std::set<NavVoxel> used;
            while (lv.size() < 8) { const NavVoxel v = openVoxel(r, g); if (used.insert(v).second) lv.push_back(v); }
            for (uint32_t k = 0; k < 5; ++k) {
                GridLink l; l.from = k; l.to = 7 - k; l.cost = 10 + r.next() % 40; l.bidirectional = k % 2 == 0; l.enabled = k != 3;
                ls.push_back(l);
            }
        }
        const GridLinks links(uint32_t(lv.size()), ls);
        const GridLinks* L = links.empty() ? nullptr : &links;
        SparseFlowLinks sl{lv, L};
        // region variants: none, radius, corridor
        for (int rv = 0; rv < 3; ++rv) {
            SparseFlowRegion region;
            std::function<bool(int, int, int)> allowed = [](int, int, int) { return true; };
            std::vector<NavVoxel> gb;
            for (const auto& gl : goals) gb.push_back(navBrickOf(gl));
            if (rv == 1) {
                region.brickRadius = 0;
                allowed = [gb](int x, int y, int z) { for (const auto& b : gb) if (std::max({std::abs(b[0] - x), std::abs(b[1] - y), std::abs(b[2] - z)}) <= 0) return true; return false; };
            } else if (rv == 2) {
                const NavVoxel a = openVoxel(r, g);
                const NavVoxel route[] = {a, goals[0]};
                region.useCorridor = true;
                region.corridor = sparseFlowCorridor(route, 0);
                auto cor = region.corridor;
                allowed = [cor](int x, int y, int z) { return std::binary_search(cor.begin(), cor.end(), NavVoxel{x, y, z}); };
            }
            const Oracle o{g, allowed};
            const auto want = o.field(goals, L, lv);
            SparseVolumeFlowField f;
            const bool ok = f.build(vol, goals, region, sl);
            const std::string at = "dense scene " + std::to_string(sc) + " region " + std::to_string(rv);
            check(ok, at + " build");
            compareField(f, o, want, L, lv, at, reached, linkMoves);
            // walks from random reached voxels
            for (int k = 0; k < 40; ++k) {
                const NavVoxel v{int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz))};
                const int64_t w = want[g.index(v[0], v[1], v[2])];
                if (w == INT64_MAX) continue;
                check(walk(f, o, L, v) == w, at + " walk cost");
                ++walks;
            }
            // only reached bricks are stored
            for (std::size_t b = 0; b < f.brickCount(); ++b) {
                bool any = false;
                for (uint32_t v : f.brickValues(b)) any |= v != kSparseFlowInfinity;
                check(any, at + " stored brick without a reached voxel");
            }
            ++scenes;
        }
    }
    check(linkMoves > 0, "link moves used");
    std::printf("dense parity: %zu scenes, %zu reached voxels, %zu walks, %zu link moves\n", scenes, reached, walks, linkMoves);
}

// Field state equality (keys, values, directions).
bool sameField(const SparseVolumeFlowField& a, const SparseVolumeFlowField& b) {
    if (a.brickKeys() != b.brickKeys()) return false;
    for (std::size_t i = 0; i < a.brickCount(); ++i) {
        const auto va = a.brickValues(i), vb = b.brickValues(i), da = a.brickDirections(i), db = b.brickDirections(i);
        if (!std::equal(va.begin(), va.end(), vb.begin()) || !std::equal(da.begin(), da.end(), db.begin())) return false;
    }
    return true;
}

void testUpdate() {
    std::size_t updates = 0;
    uint64_t updSettled = 0, fullSettled = 0;
    for (uint32_t sc = 0; sc < 6; ++sc) {
        Rng r{5000 + sc};
        VolumeGrid g = randomGrid(r, 30 + int(sc) * 3, 12, 26, 12);
        std::vector<NavVoxel> goals{openVoxel(r, g)};
        std::vector<NavVoxel> lv;
        std::set<NavVoxel> used;
        while (lv.size() < 6) { const NavVoxel v = openVoxel(r, g); if (used.insert(v).second) lv.push_back(v); }
        std::vector<GridLink> ls;
        for (uint32_t k = 0; k < 3; ++k) { GridLink l; l.from = k; l.to = 5 - k; l.cost = 15 + r.next() % 30; l.bidirectional = k == 1; ls.push_back(l); }
        GridLinks links(uint32_t(lv.size()), ls);
        const SparseFlowLinks sl{lv, sc % 2 ? &links : nullptr};
        SparseFlowRegion region;
        if (sc >= 4) region.brickRadius = 2;
        SparseVolumeFlowField f;
        SparseNavVolume vol = sparseNavFromGrid(g);
        check(f.build(vol, goals, region, sl), "update base build");
        for (int step = 0; step < 8; ++step) {
            // change 1-3 bricks: random toggles, a brick filled solid, a brick cleared
            std::vector<NavVoxel> changed;
            const int nb = 1 + int(r.next() % 3);
            for (int k = 0; k < nb; ++k) {
                const NavVoxel key{int32_t(r.next() % uint32_t((g.nx + 7) / 8)), int32_t(r.next() % uint32_t((g.ny + 7) / 8)), int32_t(r.next() % uint32_t((g.nz + 7) / 8))};
                const uint32_t mode = r.next() % 4;
                for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
                    const NavVoxel v = navVoxelOf(key, l);
                    if (!g.inside(v[0], v[1], v[2])) continue;
                    auto& c = g.blocked[g.index(v[0], v[1], v[2])];
                    c = mode == 0 ? 1 : mode == 1 ? 0 : (r.next() % 100 < 25 ? 1 : 0);
                }
                changed.push_back(key);
            }
            std::vector<uint32_t> switched;
            if (sl.links && step % 3 == 1) { const uint32_t li = r.next() % 3; links.setEnabled(li, !links.link(li).enabled); switched.push_back(li); }
            vol = sparseNavFromGrid(g);
            const bool ok = f.update(vol, changed, switched);
            updSettled += f.lastSettled();
            SparseVolumeFlowField ref;
            check(ok && ref.build(vol, goals, region, sl), "update / rebuild ran");
            fullSettled += ref.lastSettled();
            check(sameField(f, ref), "update == rebuild scene " + std::to_string(sc) + " step " + std::to_string(step));
            ++updates;
        }
    }
    std::printf("update == rebuild: %zu updates (Dijkstra expansions: update %llu, full rebuild %llu)\n", updates, (unsigned long long)updSettled,
                (unsigned long long)fullSettled);
}

void testSampling() {
    VolumeGrid g;
    g.nx = 16; g.ny = 4; g.nz = 4; g.cell = Fixed::fromInt(2); g.origin = {Fixed::fromInt(10), Fixed{}, Fixed{}};
    g.blocked.assign(std::size_t(g.nx) * g.ny * g.nz, 0);
    const SparseNavVolume vol = sparseNavFromGrid(g);
    SparseVolumeFlowField f;
    const NavVoxel goal{15, 1, 1};
    check(f.build(vol, std::vector<NavVoxel>{goal}), "sampling build");
    // an agent in voxel (3, 1, 1) moves +x
    const auto s = f.sample(Vec3{Fixed::fromInt(10 + 7), Fixed::fromInt(3), Fixed::fromInt(3)});
    check(s.valid && !s.atGoal && s.value == 120 && s.next == NavVoxel{4, 1, 1}, "sample next");
    check(s.direction == Vec3{Fixed::fromInt(1), Fixed{}, Fixed{}}, "sample unit direction");
    check(s.target == f.center({4, 1, 1}), "sample target");
    const auto at = f.sample(f.center(goal));
    check(at.valid && at.atGoal, "sample at goal");
    check(!f.sample(Vec3{Fixed::fromInt(-5), Fixed{}, Fixed{}}).valid, "sample outside");
    // diagonal direction is unit length within Q47.16 rounding
    const auto d = f.sample(f.center({0, 0, 0}));
    const Fixed len = d.direction.length();
    check(d.valid && (len - Fixed::fromInt(1)).raw <= 4 && (Fixed::fromInt(1) - len).raw <= 4, "diagonal unit");
}

double ms(std::chrono::steady_clock::time_point a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); }

void testBigSparse() {
    using sparse_nav_detail::appendBrick;
    // 4096^3 open air with a few mixed obstacle bricks
    {
        SparseNavVolume vol;
        vol.lo = {0, 0, 0}; vol.hi = {4096, 4096, 4096};
        std::array<uint32_t, kNavBrickMaskWords> wall{};
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if ((l & 7u) == 3u && (l >> 6) != 7u) wall[l >> 5] |= 1u << (l & 31u);   // x = 3 plane with a gap
        for (int32_t k = 250; k < 262; k += 3) appendBrick(vol, {k, 256, 256}, wall);
        const NavVoxel goal{2048, 2050, 2051};
        // unbounded field over open air: refused by maxBricks
        SparseFlowRegion open;
        open.maxBricks = 2000;
        SparseVolumeFlowField f0;
        check(!f0.build(vol, std::vector<NavVoxel>{goal}, open) && f0.overflow(), "unbounded open air overflows");
        // radius region
        SparseFlowRegion region;
        region.brickRadius = 4;
        auto t0 = std::chrono::steady_clock::now();
        SparseVolumeFlowField f;
        check(f.build(vol, std::vector<NavVoxel>{goal}, region), "4096^3 radius build");
        const double tb = ms(t0);
        check(f.brickCount() == 9 * 9 * 9, "radius brick count");
        check(f.value({2048 - 8, 2050, 2051}) == 80, "straight value");
        check(f.value({2048 + 40, 2050, 2051}) == kSparseFlowInfinity, "outside radius");
        std::printf("4096^3 open, radius 4: %zu bricks, %.1f ms, %.2f MiB, %llu expansions\n", f.brickCount(), tb, double(f.bytes()) / 1048576.0,
                    (unsigned long long)f.lastSettled());
        check(f.bytes() < std::size_t(16) << 20, "radius field memory bounded");
        // corridor along a long route, widened by one brick
        const NavVoxel a{100, 2000, 2051}, b{3900, 2100, 2051};
        const NavVoxel route[] = {a, b};
        SparseFlowRegion cor;
        cor.useCorridor = true;
        cor.corridor = sparseFlowCorridor(route, 1);
        t0 = std::chrono::steady_clock::now();
        SparseVolumeFlowField fc;
        check(fc.build(vol, std::vector<NavVoxel>{b}, cor), "4096^3 corridor build");
        const double tc = ms(t0);
        const uint32_t va = fc.value(a);
        check(va != kSparseFlowInfinity, "corridor reaches the far end");
        // value along open air equals the octile-3D distance (no obstacles in the corridor)
        check(va == uint32_t(volumeOctile({a[0], a[1], a[2]}, {b[0], b[1], b[2]})), "corridor value is the octile distance");
        std::printf("4096^3 open, corridor (%zu bricks listed): %zu bricks, %.1f ms, %.2f MiB, value %u\n", cor.corridor.size(), fc.brickCount(), tc,
                    double(fc.bytes()) / 1048576.0, va);
        check(fc.bytes() < std::size_t(64) << 20, "corridor field memory bounded");
        // sampling an agent at the far end walks it toward the goal
        const auto s = fc.sample(fc.center(a));
        check(s.valid && s.direction.x > Fixed{}, "far sample heads toward the goal");
    }
    // rock (background solid) with a long free tunnel across 4096 voxels: no region needed
    {
        SparseNavVolume vol;
        vol.lo = {0, 0, 0}; vol.hi = {4096, 4096, 4096}; vol.backgroundSolid = true;
        std::array<uint32_t, kNavBrickMaskWords> freeM{}, pillar{};
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if ((l & 7u) == 4u && ((l >> 3) & 7u) < 6u) pillar[l >> 5] |= 1u << (l & 31u);
        for (int32_t x = 0; x < 512; ++x) appendBrick(vol, {x, 200, 300}, x % 64 == 7 ? pillar : freeM);
        SparseFlowRegion region;   // unbounded: the rock bounds the field
        auto t0 = std::chrono::steady_clock::now();
        SparseVolumeFlowField f;
        check(f.build(vol, std::vector<NavVoxel>{{4090, 1603, 2403}}, region), "tunnel build");
        const double tb = ms(t0);
        check(f.brickCount() == 512, "tunnel bricks");
        check(f.value({3, 1603, 2403}) != kSparseFlowInfinity, "tunnel far end reached");
        std::printf("4096^3 rock tunnel: %zu bricks, %.1f ms, %.2f MiB, %llu expansions\n", f.brickCount(), tb, double(f.bytes()) / 1048576.0,
                    (unsigned long long)f.lastSettled());
        // carve a side pocket and update
        std::vector<NavVoxel> changed{{100, 201, 300}};
        std::vector<NavVoxel> keys = vol.keys;
        SparseNavVolume v2;
        v2.lo = vol.lo; v2.hi = vol.hi; v2.backgroundSolid = true;
        for (int32_t x = 0; x < 512; ++x) {
            appendBrick(v2, {x, 200, 300}, x % 64 == 7 ? pillar : freeM);
            if (x == 100) appendBrick(v2, {100, 201, 300}, freeM);
        }
        // keys must stay sorted: {100,201,300} sorts after {100,200,300} and before {101,200,300}
        t0 = std::chrono::steady_clock::now();
        check(f.update(v2, changed), "tunnel update");
        const double tu = ms(t0);
        SparseVolumeFlowField ref;
        ref.build(v2, std::vector<NavVoxel>{{4090, 1603, 2403}}, region);
        check(sameField(f, ref), "tunnel update == rebuild");
        std::printf("tunnel pocket update: %.1f ms, %llu expansions (rebuild %llu)\n", tu, (unsigned long long)f.lastSettled(),
                    (unsigned long long)ref.lastSettled());
    }
}

void testInvalid() {
    VolumeGrid g; g.nx = 8; g.ny = 8; g.nz = 8; g.blocked.assign(512, 0);
    const SparseNavVolume vol = sparseNavFromGrid(g);
    GridLinks links(2, {GridLink{0, 1, 10}});
    SparseVolumeFlowField f;
    check(!f.build(vol, std::vector<NavVoxel>{{1, 1, 1}}, {}, SparseFlowLinks{{{0, 0, 0}, {0, 0, 0}}, &links}), "duplicate link voxels refused");
    check(!f.build(vol, std::vector<NavVoxel>{{1, 1, 1}}, {}, SparseFlowLinks{{{0, 0, 0}}, &links}), "link table size mismatch refused");
    check(f.build(vol, std::vector<NavVoxel>{{100, 1, 1}}) && f.brickCount() == 0, "goal outside: empty field");
    SparseFlowRegion region; region.useCorridor = true;   // empty corridor: nothing allowed
    check(f.build(vol, std::vector<NavVoxel>{{1, 1, 1}}, region) && f.brickCount() == 0, "empty corridor: empty field");
    check(!sparseFlowCandidateBricks(vol, std::vector<NavVoxel>{{1, 1, 1}}, SparseFlowRegion{}).has_value(), "unbounded region has no candidates");
}
} // namespace

int main() {
    testDense();
    testUpdate();
    testSampling();
    testBigSparse();
    testInvalid();
    if (failures) { std::printf("nav_sparse_flow: %d FAILURES\n", failures); return 1; }
    std::printf("nav_sparse_flow: PASS\n");
    return 0;
}
