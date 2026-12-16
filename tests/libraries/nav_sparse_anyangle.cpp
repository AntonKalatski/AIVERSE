// NAV stage 3c: any-angle paths in sparse 3D volumes (SparseVolumeAnyAngle.h).
//  - the brick-skipping line walk equals the plain voxel walk (result, stop voxel, crossings; landings are a
//    subsequence of the plain walk and every skipped voxel lies in a free brick), and the plain walk on the sparse
//    volume equals the same walk on the dense VolumeGrid;
//  - every 26-neighbour step of VolumeNavigation.h is exactly a clear one-step segment;
//  - Theta* / Lazy Theta*: identical results on three representations of one space (sparseNavFromGrid, sparse bricks
//    over a solid background, plain line walks); every segment is clear; cost <= the 26-neighbour A* cost of
//    findVolumePath (+ one rounding unit per segment); off-mesh links, budget / partial paths, string pulling;
//  - a 4096^3 sparse volume with a few bricks: long lines and searches are fast thanks to brick skipping.
#include "engine/nav/SparseVolumeAnyAngle.h"
#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>

using namespace aiverse;
using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; if (failures < 40) std::printf("FAIL %s\n", what.c_str()); } }
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };
double msSince(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }

// Dense grid with brick structure: per 8^3 brick free, solid or mixed (random voxels).
VolumeGrid randomGrid(Rng& r, int nx, int ny, int nz, uint32_t freePct, uint32_t solidPct, uint32_t density) {
    VolumeGrid g;
    g.nx = nx; g.ny = ny; g.nz = nz; g.cell = Real::fromInt(1);
    g.blocked.assign(std::size_t(nx) * ny * nz, 0);
    for (int bz = 0; bz * 8 < nz; ++bz) for (int by = 0; by * 8 < ny; ++by) for (int bx = 0; bx * 8 < nx; ++bx) {
        const uint32_t k = r.next() % 100;
        const int type = k < freePct ? 0 : k < freePct + solidPct ? 1 : 2;
        for (int z = bz * 8; z < std::min(nz, bz * 8 + 8); ++z) for (int y = by * 8; y < std::min(ny, by * 8 + 8); ++y)
            for (int x = bx * 8; x < std::min(nx, bx * 8 + 8); ++x)
                g.blocked[g.index(x, y, z)] = type == 1 ? 1 : type == 2 ? (r.next() % 100 < density) : 0;
    }
    return g;
}
// The same space as sparse bricks over a SOLID background: only bricks holding a free voxel are stored.
SparseNavVolume carvedFrom(const VolumeGrid& g) {
    spatial::SparseBrickVolume<uint8_t> b;
    for (int z = 0; z < g.nz; ++z) for (int y = 0; y < g.ny; ++y) for (int x = 0; x < g.nx; ++x) {
        bool anyFree = false;
        const int bx = x & ~7, by = y & ~7, bz = z & ~7;
        for (int zz = bz; zz < std::min(g.nz, bz + 8) && !anyFree; ++zz) for (int yy = by; yy < std::min(g.ny, by + 8) && !anyFree; ++yy)
            for (int xx = bx; xx < std::min(g.nx, bx + 8); ++xx) if (!g.blocked[g.index(xx, yy, zz)]) { anyFree = true; break; }
        if (anyFree) b.set({x, y, z}, g.blocked[g.index(x, y, z)]);
    }
    return *sparseNavFromBricks(b, [](uint8_t v) { return v != 0; }, true, {0, 0, 0}, {g.nx, g.ny, g.nz});
}
NavVoxel randomVoxel(Rng& r, const VolumeGrid& g) { return {int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz))}; }
NavVoxel openVoxel(Rng& r, const VolumeGrid& g) { for (;;) { auto v = randomVoxel(r, g); if (!g.solid(v[0], v[1], v[2])) return v; } }
uint32_t cellIndex(const VolumeGrid& g, NavVoxel v) { return uint32_t(g.index(v[0], v[1], v[2])); }
NavVoxel voxelOfCell(const VolumeGrid& g, uint32_t i) { auto c = volumeCellAt(g, i); return {c.x, c.y, c.z}; }
int64_t aStarCost(const VolumeGrid& g, const VolumePath& p, const GridLinks* L) {
    int64_t cost = 0;
    for (std::size_t k = 1; k < p.cells.size(); ++k) {
        if (L && p.viaLink[k]) { cost += L->link(p.viaLink[k] - 1).cost; continue; }
        cost += sparseEuclid(voxelOfCell(g, p.cells[k - 1]), voxelOfCell(g, p.cells[k]));
    }
    return cost;
}

void lineEquivalence() {
    Rng r{3001};
    std::size_t lines = 0, clear = 0, skips = 0, plainSteps = 0, skipSteps = 0;
    for (int sc = 0; sc < 12; ++sc) {
        const VolumeGrid g = randomGrid(r, 20 + int(r.next() % 40), 12 + int(r.next() % 30), 16 + int(r.next() % 36), 55, 10, 8 + 4 * uint32_t(sc % 4));
        const SparseNavVolume a = sparseNavFromGrid(g), b = carvedFrom(g);
        auto dense = [&](NavVoxel p) { return g.solid(p[0], p[1], p[2]); };
        for (int q = 0; q < 400; ++q) {
            const NavVoxel s = q % 3 ? openVoxel(r, g) : randomVoxel(r, g), t = randomVoxel(r, g);
            for (const SparseNavVolume* v : {&a, &b}) {
                std::vector<NavVoxel> plain, fast;
                std::vector<bool> fastSkipped;
                const auto P = sparseLineWalk(*v, s, t, false, [&](NavVoxel x, bool) { plain.push_back(x); });
                const auto F = sparseLineWalk(*v, s, t, true, [&](NavVoxel x, bool sk) { fast.push_back(x); fastSkipped.push_back(sk); });
                const auto D = voxelLineWalk(dense, s, t);
                const std::string at = "line " + std::to_string(sc) + "/" + std::to_string(q);
                check(P.clear == F.clear && P.stop == F.stop && P.crossings == F.crossings, at + " skip == plain");
                check(P.clear == D.clear && P.stop == D.stop && P.crossings == D.crossings, at + " sparse == dense");
                check(P.skips == 0 && P.steps <= P.crossings, at + " plain counts");
                // landings are a subsequence of the plain walk; voxels jumped over lie in one free brick
                std::size_t j = 0;
                bool sub = true, freeOk = true;
                for (std::size_t i = 0; i < fast.size(); ++i) {
                    const std::size_t from = j;
                    while (j < plain.size() && plain[j] != fast[i]) ++j;
                    if (j == plain.size()) { sub = false; break; }
                    if (fastSkipped[i] && from > 0)
                        for (std::size_t m = from; m <= j; ++m)
                            if (v->brickState(navBrickOf(plain[m])) != NavBrickState::Free || navBrickOf(plain[m]) != navBrickOf(plain[from - 1])) freeOk = false;
                    ++j;
                }
                check(sub, at + " landings subsequence");
                check(freeOk, at + " skipped voxels in one free brick");
                ++lines; clear += P.clear; skips += F.skips; plainSteps += P.steps; skipSteps += F.steps;
            }
        }
        // every 26-neighbour step is exactly a clear one-step segment
        for (int q = 0; q < 300; ++q) {
            const NavVoxel c = openVoxel(r, g);
            for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy && !dz) continue;
                const bool step = sparseStepLegal(dense, c, dx, dy, dz);
                check(step == sparseLineOfSight(a, c, {c[0] + dx, c[1] + dy, c[2] + dz}), "neighbour step == line");
            }
        }
    }
    check(clear > lines / 10 && clear < lines && skips > 0 && skipSteps < plainSteps, "line coverage");
    std::printf("lines: %zu walks (%zu clear) skip == plain == dense; %zu brick jumps, %zu plain steps vs %zu with skipping\n", lines, clear, skips,
                plainSteps, skipSteps);
}

void searches() {
    Rng r{3002};
    std::size_t queries = 0, reached = 0, shorterTheta = 0, shorterLazy = 0, lazyFewerTests = 0;
    uint64_t testsTheta = 0, testsLazy = 0;
    for (int sc = 0; sc < 10; ++sc) {
        const VolumeGrid g = randomGrid(r, 16 + int(r.next() % 24), 10 + int(r.next() % 14), 14 + int(r.next() % 20), 45, 12, 12 + 3 * uint32_t(sc % 5));
        const SparseNavVolume a = sparseNavFromGrid(g), b = carvedFrom(g);
        for (int q = 0; q < 30; ++q) {
            const NavVoxel s = openVoxel(r, g), t = openVoxel(r, g);
            const auto A = findVolumePath(g, volumeCenter(g, {s[0], s[1], s[2]}), volumeCenter(g, {t[0], t[1], t[2]}), 1u << 30, false);
            check(A.has_value(), "A* answered");
            for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
                const std::string at = std::string(mode == SparseAnyAngleMode::ThetaStar ? "theta " : "lazy ") + std::to_string(sc) + "/" + std::to_string(q);
                SparseAnyAngleOptions o;
                o.mode = mode;
                const auto p = sparseAnyAngleSearch(a, s, t, o);
                const auto pb = sparseAnyAngleSearch(b, s, t, o);
                o.skipBricks = false;
                const auto pc = sparseAnyAngleSearch(a, s, t, o);
                for (const auto* x : {&pb, &pc})
                    check(x->vertices == p.vertices && x->cost == p.cost && x->expanded == p.expanded && x->reached == p.reached &&
                              x->lineTests == p.lineTests, at + " identical on every representation");
                check(p.reached == !A->partial, at + " reachability == A*");
                check(!p.vertices.empty() && p.vertices.front() == s && (!p.reached || p.vertices.back() == t), at + " ends");
                check(p.cost == sparseAnyPathCost(p.vertices), at + " cost == segment sum");
                bool los = true;
                for (std::size_t k = 1; k < p.vertices.size(); ++k) los &= sparseLineOfSight(a, p.vertices[k - 1], p.vertices[k]);
                check(los, at + " every segment clear");
                if (p.reached) {
                    const int64_t ac = aStarCost(g, *A, nullptr);
                    check(int64_t(p.cost) <= ac + int64_t(p.vertices.size()), at + " cost <= A* (+ rounding)");
                    (mode == SparseAnyAngleMode::ThetaStar ? shorterTheta : shorterLazy) += int64_t(p.cost) < ac;
                }
                (mode == SparseAnyAngleMode::ThetaStar ? testsTheta : testsLazy) += p.lineTests;
                if (mode == SparseAnyAngleMode::ThetaStar) reached += p.reached;
            }
            ++queries;
        }
    }
    check(reached > queries / 2 && shorterTheta > reached / 2 && shorterLazy > reached / 2 && testsLazy < testsTheta, "search coverage");
    (void)lazyFewerTests;
    std::printf("searches: %zu queries x 3 representations identical, %zu reached; shorter than 26-neighbour A*: Theta* %zu, Lazy %zu; line tests Theta* %llu, Lazy %llu\n",
                queries, reached, shorterTheta, shorterLazy, (unsigned long long)testsTheta, (unsigned long long)testsLazy);
}

void links() {
    Rng r{3003};
    std::size_t routes = 0, linkSteps = 0;
    for (int sc = 0; sc < 6; ++sc) {
        VolumeGrid g = randomGrid(r, 24, 12, 20, 60, 5, 10);
        for (int y = 0; y < g.ny; ++y) for (int z = 0; z < g.nz; ++z) g.blocked[g.index(11, y, z)] = 1;   // a wall: only links cross it
        const SparseNavVolume v = sparseNavFromGrid(g);
        std::vector<NavVoxel> ends;
        std::vector<GridLink> ls, dl;
        for (int k = 0; k < 4 + sc; ++k) {
            NavVoxel a = openVoxel(r, g), b = openVoxel(r, g);
            if (a == b || std::find(ends.begin(), ends.end(), a) != ends.end() || std::find(ends.begin(), ends.end(), b) != ends.end()) continue;
            GridLink l;
            l.from = uint32_t(ends.size()); ends.push_back(a);
            l.to = uint32_t(ends.size()); ends.push_back(b);
            l.cost = 15 + r.next() % 50; l.bidirectional = k % 2 == 0; l.enabled = k % 5 != 4;
            ls.push_back(l);
            GridLink d = l; d.from = cellIndex(g, a); d.to = cellIndex(g, b);
            dl.push_back(d);
        }
        const SparseVolumeLinks SL = makeSparseVolumeLinks(v, ends, ls);
        const GridLinks DL(uint32_t(g.blocked.size()), dl);
        for (int q = 0; q < 30; ++q) {
            const NavVoxel s = openVoxel(r, g), t = openVoxel(r, g);
            const auto A = findVolumePath(g, volumeCenter(g, {s[0], s[1], s[2]}), volumeCenter(g, {t[0], t[1], t[2]}), 1u << 30, false, &DL);
            for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
                const std::string at = "links " + std::to_string(sc) + "/" + std::to_string(q) + (mode == SparseAnyAngleMode::ThetaStar ? " theta" : " lazy");
                SparseAnyAngleOptions o;
                o.mode = mode; o.links = &SL;
                const auto p = sparseAnyAngleSearch(v, s, t, o);
                check(p.reached == !A->partial, at + " reachability == A* with links");
                check(p.viaLink.size() == p.vertices.size(), at + " via flags");
                check(p.cost == sparseAnyPathCost(p.vertices, p.viaLink, &SL), at + " cost");
                for (std::size_t k = 1; k < p.vertices.size(); ++k) {
                    if (p.viaLink[k]) {
                        const auto& l = SL.links.link(p.viaLink[k] - 1);
                        const bool fwd = ends[l.from] == p.vertices[k - 1] && ends[l.to] == p.vertices[k];
                        const bool back = l.bidirectional && ends[l.to] == p.vertices[k - 1] && ends[l.from] == p.vertices[k];
                        check(l.enabled && (fwd || back), at + " link step joins its endpoints");
                        ++linkSteps;
                    } else check(sparseLineOfSight(v, p.vertices[k - 1], p.vertices[k]), at + " segment clear");
                }
                if (p.reached) check(int64_t(p.cost) <= aStarCost(g, *A, &DL) + int64_t(p.vertices.size()), at + " cost <= A* with links");
                routes += p.reached;
            }
        }
    }
    // a cheap teleport in open space is used and kept as an edge (never replaced by a line of sight)
    VolumeGrid g; g.nx = 40; g.ny = 8; g.nz = 8; g.cell = Real::fromInt(1); g.blocked.assign(std::size_t(40) * 64, 0);
    const SparseNavVolume v = sparseNavFromGrid(g);
    GridLink l; l.from = 0; l.to = 1; l.cost = 5;
    const SparseVolumeLinks SL = makeSparseVolumeLinks(v, {{3, 4, 4}, {36, 4, 4}}, {l});
    for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
        SparseAnyAngleOptions o; o.mode = mode; o.links = &SL;
        const auto p = sparseAnyAngleSearch(v, {1, 4, 4}, {38, 4, 4}, o);
        const std::vector<NavVoxel> want{{1, 4, 4}, {3, 4, 4}, {36, 4, 4}, {38, 4, 4}};
        check(p.reached && p.vertices == want && p.viaLink == std::vector<uint32_t>{0, 0, 1, 0} && p.cost == 20 + 5 + 20, "teleport kept as an edge");
        std::vector<uint32_t> via;
        const auto pulled = sparseStringPull(v, p.vertices, p.viaLink, ~std::size_t(0), &via);
        check(pulled == want && via == p.viaLink, "string pulling keeps the link");
    }
    check(routes > 0 && linkSteps > 0, "link coverage");
    std::printf("links: %zu routes reachability == A* with links, %zu link steps, teleport kept\n", routes, linkSteps);
}

void budgetAndPull() {
    Rng r{3004};
    std::size_t partials = 0, pulls = 0, pulledShorter = 0;
    for (int sc = 0; sc < 6; ++sc) {
        const VolumeGrid g = randomGrid(r, 30, 14, 26, 50, 10, 15);
        const SparseNavVolume v = sparseNavFromGrid(g);
        for (int q = 0; q < 20; ++q) {
            const NavVoxel s = openVoxel(r, g), t = openVoxel(r, g);
            for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
                SparseAnyAngleOptions o; o.mode = mode; o.maxExpanded = 10 + r.next() % 30;
                const auto full = sparseAnyAngleSearch(v, s, t, {mode});
                const auto p = sparseAnyAngleSearch(v, s, t, o);
                if (p.partial) {
                    ++partials;
                    check(p.expanded == o.maxExpanded || (!full.reached && p.expanded == full.expanded), "budget respected");
                    check(!p.vertices.empty() && p.vertices.front() == s && p.cost == sparseAnyPathCost(p.vertices), "partial path well formed");
                    for (std::size_t k = 1; k < p.vertices.size(); ++k) check(sparseLineOfSight(v, p.vertices[k - 1], p.vertices[k]), "partial segment clear");
                    check(sparseEuclid(p.vertices.back(), t) <= sparseEuclid(s, t), "partial ends nearer to the goal");
                } else check(p.vertices == full.vertices && p.cost == full.cost, "within budget == unbounded");
            }
            // string pulling of the raw 26-neighbour A* path
            const auto A = findVolumePath(g, volumeCenter(g, {s[0], s[1], s[2]}), volumeCenter(g, {t[0], t[1], t[2]}), 1u << 30, false);
            if (A && !A->partial) {
                std::vector<NavVoxel> raw;
                for (uint32_t c : A->cells) raw.push_back(voxelOfCell(g, c));
                const auto pulled = sparseStringPull(v, raw);
                check(pulled.front() == raw.front() && pulled.back() == raw.back() && pulled.size() <= raw.size(), "pull ends");
                for (std::size_t k = 1; k < pulled.size(); ++k) check(sparseLineOfSight(v, pulled[k - 1], pulled[k]), "pulled segment clear");
                check(sparseAnyPathCost(pulled) <= sparseAnyPathCost(raw) + pulled.size(), "pull not longer");
                ++pulls; pulledShorter += pulled.size() < raw.size();
            }
        }
    }
    // unreachable goal: enclosed voxel
    VolumeGrid g; g.nx = 12; g.ny = 12; g.nz = 12; g.cell = Real::fromInt(1); g.blocked.assign(1728, 0);
    for (int z = 5; z <= 7; ++z) for (int y = 5; y <= 7; ++y) for (int x = 5; x <= 7; ++x) if (x != 6 || y != 6 || z != 6) g.blocked[g.index(x, y, z)] = 1;
    const SparseNavVolume v = sparseNavFromGrid(g);
    const auto p = sparseThetaStar(v, {0, 0, 0}, {6, 6, 6});
    check(!p.reached && p.partial && p.expanded == 1728 - 27 && !p.vertices.empty(), "unreachable goal: partial after full expansion");
    check(partials > 0 && pulls > 0 && pulledShorter > 0, "budget / pull coverage");
    std::printf("budget: %zu partial paths; string pulling: %zu A* paths (%zu shortened)\n", partials, pulls, pulledShorter);
}

void bigSparse() {
    // 4096^3 bounds, free background, a few bricks: a solid slab with a gap and some mixed bricks
    spatial::SparseBrickVolume<uint8_t> b;
    for (int y = 0; y < 64; ++y) for (int z = 0; z < 64; ++z) if (y >= 40 || z >= 40) for (int x = 2048; x < 2056; ++x) b.set({x, 1000 + y, 1000 + z}, 1);
    for (int k = 0; k < 6; ++k) for (int i = 0; i < 512; i += 3) b.set({1024 + 8 * k * 37 + (i & 7), 1100 + ((i >> 3) & 7), 1200 + (i >> 6)}, 1);
    const auto v = *sparseNavFromBricks(b, [](uint8_t x) { return x != 0; }, false, {0, 0, 0}, {4096, 4096, 4096});
    std::printf("big: 4096^3 bounds, %zu bricks stored\n", v.keys.size());
    const NavVoxel s{10, 20, 30}, t{4080, 3900, 3700};
    auto t0 = std::chrono::steady_clock::now();
    SparseLineResult F;
    for (int k = 0; k < 100; ++k) F = sparseLineWalk(v, s, t, true);
    const double fastMs = msSince(t0) / 100;
    t0 = std::chrono::steady_clock::now();
    const auto P = sparseLineWalk(v, s, t, false);
    const double plainMs = msSince(t0);
    check(F.clear == P.clear && F.crossings == P.crossings && F.stop == P.stop && F.clear, "big line skip == plain");
    std::printf("big line (%u crossings): skipping %.3f ms (%u jumps, %u steps), plain %.3f ms (%u steps)\n", P.crossings, fastMs, F.skips, F.steps, plainMs, P.steps);
    // a blocked line through the slab, then searches around it
    const NavVoxel a{2000, 1050, 1010}, c{2100, 1052, 1015};   // behind the slab (the gap is y, z < 1040)
    check(!sparseLineOfSight(v, a, c) && !sparseLineWalk(v, a, c, false).clear, "slab blocks");
    for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
        SparseAnyAngleOptions o; o.mode = mode;
        t0 = std::chrono::steady_clock::now();
        const auto p = sparseAnyAngleSearch(v, a, c, o);
        const double ms = msSince(t0);
        bool los = true;
        for (std::size_t k = 1; k < p.vertices.size(); ++k) los &= sparseLineOfSight(v, p.vertices[k - 1], p.vertices[k]);
        check(p.reached && los && p.vertices.size() >= 3, "big search around the slab");
        o.skipBricks = false;
        t0 = std::chrono::steady_clock::now();
        const auto pp = sparseAnyAngleSearch(v, a, c, o);
        const double plain = msSince(t0);
        check(pp.vertices == p.vertices && pp.cost == p.cost && pp.expanded == p.expanded, "big search skip == plain");
        std::printf("big %s around the slab: %zu vertices, cost %u, %u expanded, %u line tests: %.1f ms skipping, %.1f ms plain\n",
                    mode == SparseAnyAngleMode::ThetaStar ? "Theta*" : "Lazy Theta*", p.vertices.size(), p.cost, p.expanded, p.lineTests, ms, plain);
    }
    // long straight shot through open space
    for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
        SparseAnyAngleOptions o; o.mode = mode;
        const NavVoxel s2{100, 100, 100}, t2{560, 410, 330};
        t0 = std::chrono::steady_clock::now();
        const auto p = sparseAnyAngleSearch(v, s2, t2, o);
        const double ms = msSince(t0);
        check(p.reached && p.vertices.size() == 2 && p.cost == sparseEuclid(s2, t2), "big straight shot is one segment");
        o.skipBricks = false;
        t0 = std::chrono::steady_clock::now();
        const auto pp = sparseAnyAngleSearch(v, s2, t2, o);
        const double plain = msSince(t0);
        check(pp.vertices == p.vertices && pp.expanded == p.expanded, "big straight shot skip == plain");
        std::printf("big %s straight shot (%u crossings): %u expanded, %u line tests, %.1f ms skipping, %.1f ms plain\n",
                    mode == SparseAnyAngleMode::ThetaStar ? "Theta*" : "Lazy Theta*", sparseLineWalk(v, s2, t2).crossings, p.expanded, p.lineTests, ms, plain);
    }
}
} // namespace

int main(int argc, char** argv) {
    constexpr struct { std::string_view name; void (*run)(); } groups[] = {
        {"lines", lineEquivalence}, {"searches", searches}, {"links", links},
        {"budget", budgetAndPull}, {"big", bigSparse},
    };
    bool ran = false;
    for (const auto& group : groups) {
        if (argc == 1 || (argc == 2 && group.name == argv[1])) {
            group.run();
            ran = true;
        }
    }
    if (!ran) {
        std::fprintf(stderr, "Expected no arguments or one group: lines, searches, links, budget, big\n");
        return 2;
    }
    if (failures) { std::printf("nav sparse any-angle: %d failures\n", failures); return 1; }
    std::printf("nav sparse any-angle PASS\n");
    return 0;
}
