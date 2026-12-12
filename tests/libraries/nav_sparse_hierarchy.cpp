// Hierarchical search over SparseNavVolume (NAV stage 3a): reachability equals a brute-force Dijkstra on the dense
// equivalent; every refined path is valid (free voxels, no corner cut, enabled links) and costs exactly the optimum of
// the abstract graph (checked by an independent Dijkstra over cluster data); incremental update equals a full build;
// octree / grid adapters equal the source voxel by voxel; a 4096^3 sparse volume builds and answers quickly.
#include "engine/nav/SparseVolumeHierarchy.h"
#include <chrono>
#include <cstdio>
#include <map>
#include <queue>
#include <string>

using namespace aiverse;
using namespace aiverse::nav;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); } }
struct Rng { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } };
double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// VolumeNavigation's step rule on any solid() source; -1 when illegal.
template <class V> int64_t stepCost(const V& v, NavVoxel c, NavVoxel d) {
    if (v.solid(c[0] + d[0], c[1] + d[1], c[2] + d[2]) || v.solid(c[0], c[1], c[2])) return -1;
    const int axes = (d[0] != 0) + (d[1] != 0) + (d[2] != 0);
    if (axes > 1 && ((d[0] && v.solid(c[0] + d[0], c[1], c[2])) || (d[1] && v.solid(c[0], c[1] + d[1], c[2])) || (d[2] && v.solid(c[0], c[1], c[2] + d[2])))) return -1;
    return axes == 1 ? 10 : axes == 2 ? 14 : 17;
}
// Dense Dijkstra over the 26 steps and the enabled links (link nodes = anchor ids mapped to cells).
int64_t denseDijkstra(const VolumeGrid& g, const GridLinks* L, const std::vector<NavVoxel>& anchors, uint32_t s, uint32_t t) {
    std::vector<int64_t> d(g.blocked.size(), INT64_MAX);
    std::map<uint32_t, uint32_t> anchorOfCell;
    for (uint32_t i = 0; i < anchors.size(); ++i) anchorOfCell[uint32_t(g.index(anchors[i][0], anchors[i][1], anchors[i][2]))] = i;
    std::priority_queue<std::pair<int64_t, uint32_t>, std::vector<std::pair<int64_t, uint32_t>>, std::greater<>> q;
    d[s] = 0; q.push({0, s});
    while (!q.empty()) {
        auto [du, u] = q.top(); q.pop();
        if (du != d[u]) continue;
        if (u == t) return du;
        const VolumeCell c = volumeCellAt(g, u);
        for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy && !dz) continue;
            const int64_t w = stepCost(g, {c.x, c.y, c.z}, {dx, dy, dz});
            if (w < 0) continue;
            const uint32_t v = uint32_t(g.index(c.x + dx, c.y + dy, c.z + dz));
            if (du + w < d[v]) { d[v] = du + w; q.push({d[v], v}); }
        }
        auto it = anchorOfCell.find(u);
        if (L && it != anchorOfCell.end()) L->forOut(it->second, [&](uint32_t e) {
            const auto& x = L->edge(e);
            const NavVoxel to = anchors[x.to];
            if (!L->enabled(e) || g.solid(to[0], to[1], to[2])) return;
            const uint32_t v = uint32_t(g.index(to[0], to[1], to[2]));
            if (du + x.cost < d[v]) { d[v] = du + x.cost; q.push({d[v], v}); }
        });
    }
    return -1;
}
// Independent Dijkstra over the abstract graph defined by the cluster data (start / goal rows by brute force).
int64_t abstractDijkstra(const SparseVolumeHierarchy& H, const GridLinks* L, NavVoxel s, NavVoxel g) {
    const auto& vol = H.volume();
    auto rowFrom = [&](NavVoxel a, bool reverse) {
        // Dijkstra inside a's brick (forward from a, or reverse to a)
        const NavVoxel key = navBrickOf(a);
        std::map<NavVoxel, int64_t> d;
        std::priority_queue<std::pair<int64_t, NavVoxel>, std::vector<std::pair<int64_t, NavVoxel>>, std::greater<>> q;
        d[a] = 0; q.push({0, a});
        while (!q.empty()) {
            auto [du, u] = q.top(); q.pop();
            if (du != d[u]) continue;
            for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy && !dz) continue;
                const NavVoxel v = reverse ? NavVoxel{u[0] - dx, u[1] - dy, u[2] - dz} : NavVoxel{u[0] + dx, u[1] + dy, u[2] + dz};
                if (navBrickOf(v) != key) continue;
                const int64_t w = reverse ? stepCost(vol, v, {dx, dy, dz}) : stepCost(vol, u, {dx, dy, dz});
                if (w < 0) continue;
                auto it = d.find(v);
                if (it == d.end() || du + w < it->second) { d[v] = du + w; q.push({du + w, v}); }
            }
        }
        return d;
    };
    const auto fromS = rowFrom(s, false), toG = rowFrom(g, true);
    std::map<NavVoxel, int64_t> d;
    std::priority_queue<std::pair<int64_t, NavVoxel>, std::vector<std::pair<int64_t, NavVoxel>>, std::greater<>> q;
    d[s] = 0; q.push({0, s});
    auto push = [&](NavVoxel v, int64_t c) { auto it = d.find(v); if (it == d.end() || c < it->second) { d[v] = c; q.push({c, v}); } };
    while (!q.empty()) {
        auto [du, u] = q.top(); q.pop();
        if (du != d[u]) continue;
        if (u == g) return du;
        const NavVoxel key = navBrickOf(u);
        const SparseCluster C = H.cluster(key);
        uint32_t i = kSparseInf;
        for (size_t j = 0; j < C.nodes.size(); ++j) if (navVoxelOf(key, C.nodes[j]) == u) i = uint32_t(j);
        const size_t k = C.nodes.size();
        if (u == s) {
            for (size_t j = 0; j < k; ++j) { auto it = fromS.find(navVoxelOf(key, C.nodes[j])); if (it != fromS.end()) push(navVoxelOf(key, C.nodes[j]), du + it->second); }
            if (navBrickOf(g) == key) { auto it = fromS.find(g); if (it != fromS.end()) push(g, du + it->second); }
        }
        if (i == kSparseInf) continue;
        for (size_t j = 0; j < k; ++j) if (C.dist[i * k + j] != kSparseInf) push(navVoxelOf(key, C.nodes[j]), du + C.dist[i * k + j]);
        if (navBrickOf(g) == key) { auto it = toG.find(u); if (it != toG.end()) push(g, du + it->second); }
        for (uint32_t x = C.crossFirst[i]; x < C.crossFirst[i + 1]; ++x) push(C.cross[x].to, du + C.cross[x].cost);
        if (L && C.anchor[i] != kSparseNoAnchor) L->forOut(C.anchor[i], [&](uint32_t e) {
            const auto& x = L->edge(e);
            if (L->enabled(e) && !vol.solid(H.anchors()[x.to])) push(H.anchors()[x.to], du + x.cost);
        });
    }
    return -1;
}
// Validity of a refined path; returns its cost (or -1).
int64_t pathCost(const SparseVolumeHierarchy& H, const GridLinks* L, const SparseHierarchyPath& p, const std::string& at, size_t* linkSteps = nullptr) {
    const auto& vol = H.volume();
    int64_t cost = 0;
    check(p.voxels.size() == p.viaLink.size(), at + " viaLink size");
    for (const auto& v : p.voxels) if (vol.solid(v)) { check(false, at + " solid voxel on path"); return -1; }
    for (size_t k = 1; k < p.voxels.size(); ++k) {
        const NavVoxel a = p.voxels[k - 1], b = p.voxels[k];
        if (p.viaLink[k]) {
            const uint32_t l = p.viaLink[k] - 1;
            const auto& lk = L->link(l);
            const NavVoxel f = H.anchors()[lk.from], t = H.anchors()[lk.to];
            const bool fwd = f == a && t == b, rev = lk.bidirectional && t == a && f == b;
            check(lk.enabled && (fwd || rev), at + " link step " + std::to_string(k));
            cost += lk.cost;
            if (linkSteps) ++*linkSteps;
            continue;
        }
        const NavVoxel d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const bool oneStep = std::abs(d[0]) <= 1 && std::abs(d[1]) <= 1 && std::abs(d[2]) <= 1 && (d[0] || d[1] || d[2]);
        const int64_t w = oneStep ? stepCost(vol, a, d) : -1;
        if (w < 0) { check(false, at + " illegal step " + std::to_string(k)); return -1; }
        cost += w;
    }
    return cost;
}

VolumeGrid randomGrid(Rng& r, int32_t nx, int32_t ny, int32_t nz, uint32_t pct) {
    VolumeGrid g; g.nx = nx; g.ny = ny; g.nz = nz; g.cell = Fixed::fromInt(1);
    g.blocked.assign(size_t(nx) * ny * nz, 0);
    for (auto& c : g.blocked) c = r.next() % 100 < pct;
    // walls with holes and an all-solid brick region make clusters matter
    for (int32_t z = 0; z < nz; ++z) for (int32_t y = 0; y < ny; ++y) if (r.next() % 7) g.blocked[g.index(nx / 2, y, z)] = 1;
    for (int32_t z = 0; z < std::min(nz, 8); ++z) for (int32_t y = 0; y < std::min(ny, 8); ++y) for (int32_t x = 0; x < std::min(nx, 8); ++x) g.blocked[g.index(x, y, z)] = 1;
    // an all-free brick
    for (int32_t z = 8; z < std::min(nz, 16); ++z) for (int32_t y = 8; y < std::min(ny, 16); ++y) for (int32_t x = 16; x < std::min(nx, 24); ++x) g.blocked[g.index(x, y, z)] = 0;
    return g;
}

void testAdapters() {
    Rng r{77};
    // grid -> sparse equals the grid everywhere (including one voxel around the bounds)
    for (int sc = 0; sc < 3; ++sc) {
        const VolumeGrid g = randomGrid(r, 13 + sc * 7, 9 + sc * 5, 17 + sc, 30);
        const SparseNavVolume v = sparseNavFromGrid(g);
        bool same = true;
        for (int32_t z = -1; z <= g.nz; ++z) for (int32_t y = -1; y <= g.ny; ++y) for (int32_t x = -1; x <= g.nx; ++x) same = same && v.solid(x, y, z) == g.solid(x, y, z);
        check(same, "grid adapter scene " + std::to_string(sc));
    }
    // octree -> sparse equals lookup + solidOf, open air and rock backgrounds; only occupied subtrees are visited
    for (uint32_t levels : {2u, 3u, 5u, 7u}) {
        const uint32_t side = 1u << levels;
        std::vector<spatial::SvoVoxel> vox;
        for (uint32_t k = 0; k < std::min<uint32_t>(side * side * side / 3, 4000); ++k) {
            spatial::SvoVoxel s; s.p = {r.next() % side, r.next() % side, r.next() % side}; s.value = r.next() % 4; vox.push_back(s);
        }
        spatial::SparseVoxelOctree svo; svo.build(levels, vox);
        for (bool bg : {false, true}) {
            auto solidOf = [](uint32_t value) { return value != 0; };   // value 0 = carved / free cell
            const auto v = sparseNavFromOctree(svo, solidOf, bg);
            check(v.has_value(), "octree adapter builds");
            if (!v) continue;
            bool same = true;
            for (uint32_t z = 0; z < side; ++z) for (uint32_t y = 0; y < side; ++y) for (uint32_t x = 0; x < side; ++x) {
                uint32_t value = 0;
                const bool occ = svo.lookup(x, y, z, value);
                const bool want = occ ? solidOf(value) : bg;
                same = same && v->solid(int32_t(x), int32_t(y), int32_t(z)) == want;
            }
            same = same && v->solid(-1, 0, 0) && v->solid(0, int32_t(side), 0);
            check(same, "octree adapter levels " + std::to_string(levels) + (bg ? " rock" : " air"));
        }
    }
    // a 1024^3 octree with a few hundred voxels converts without touching the empty space
    {
        std::vector<spatial::SvoVoxel> vox;
        for (int k = 0; k < 300; ++k) { spatial::SvoVoxel s; s.p = {r.next() % 1024, r.next() % 1024, r.next() % 1024}; s.value = 1; vox.push_back(s); }
        spatial::SparseVoxelOctree svo; svo.build(10, vox);
        const auto t0 = std::chrono::steady_clock::now();
        const auto v = sparseNavFromOctree(svo, [](uint32_t) { return true; }, false);
        const double ms = msSince(t0);
        check(v && v->keys.size() <= 300 && v->hi[0] == 1024, "big octree adapter");
        std::printf("  octree 1024^3, 300 voxels -> %zu bricks in %.3f ms\n", v ? v->keys.size() : 0, ms);
    }
}

struct SceneStats { size_t routes = 0, unreachable = 0, linkSteps = 0; double worst = 1.0, sum = 0, weightedSum = 0; size_t compared = 0, weighted = 0; };

void testDenseScenes(SceneStats& st) {
    for (uint32_t sc = 0; sc < 8; ++sc) {
        Rng r{1000 + sc};
        const int32_t nx = 20 + int32_t(sc * 3), ny = 12 + int32_t(sc % 3) * 5, nz = 17 + int32_t(sc % 2) * 8;
        VolumeGrid g = randomGrid(r, nx, ny, nz, sc % 3 == 0 ? 15 : 28);
        if (sc % 4 == 3)   // a closed wall: half the queries are unreachable without links
            for (int32_t z = 0; z < nz; ++z) for (int32_t y = 0; y < ny; ++y) g.blocked[g.index(nx / 2, y, z)] = 1;
        const SparseNavVolume v = sparseNavFromGrid(g);
        const uint32_t N = uint32_t(g.blocked.size());
        auto openCell = [&] { for (;;) { const uint32_t c = r.next() % N; if (!g.blocked[c]) return c; } };
        auto voxelOf = [&](uint32_t c) { const VolumeCell x = volumeCellAt(g, c); return NavVoxel{x.x, x.y, x.z}; };
        // anchors: free voxels plus one solid one (never used); links over anchor ids
        std::vector<NavVoxel> anchors;
        std::map<uint32_t, int> used;
        while (anchors.size() < 8) { const uint32_t c = openCell(); if (!used[c]++) anchors.push_back(voxelOf(c)); }
        for (uint32_t c = 0; c < N; ++c) if (g.blocked[c]) { anchors.push_back(voxelOf(c)); break; }
        std::vector<GridLink> ls;
        for (uint32_t k = 0; k < 6; ++k) {
            GridLink l; l.from = r.next() % uint32_t(anchors.size()); do l.to = r.next() % uint32_t(anchors.size()); while (l.to == l.from);
            l.cost = 15 + r.next() % 60; l.bidirectional = k % 2 == 0; l.enabled = k != 5; ls.push_back(l);
        }
        const GridLinks links(uint32_t(anchors.size()), ls);
        SparseVolumeHierarchy H;
        check(H.build(v, anchors), "build scene " + std::to_string(sc));
        for (int pass = 0; pass < 2; ++pass) {
            const GridLinks* L = pass ? &links : nullptr;
            for (int q = 0; q < 30; ++q) {
                const uint32_t sc0 = openCell(), tc = openCell();
                const NavVoxel s = voxelOf(sc0), t = voxelOf(tc);
                const std::string at = "scene " + std::to_string(sc) + (pass ? " links" : "") + " query " + std::to_string(q);
                const auto p = H.findPath(s, t, L, SparseVolumeHierarchy::kDefaultMaxExpanded, 0);   // plain A*: exact abstract optimum
                const auto w = H.findPath(s, t, L);                                                    // default weighted A*
                const int64_t opt = denseDijkstra(g, L, anchors, sc0, tc);
                check(p.has_value(), at + " answered");
                if (!p) continue;
                check(p->found == (opt >= 0), at + " reachability equals dense Dijkstra");
                check(w && w->found == p->found, at + " weighted reachability");
                if (!p->found || opt < 0) { ++st.unreachable; continue; }
                check(p->voxels.front() == s && p->voxels.back() == t, at + " ends");
                const int64_t c = pathCost(H, L, *p, at, &st.linkSteps);
                check(c == int64_t(p->cost), at + " refined cost equals abstract cost");
                check(c >= opt, at + " not below the optimum");
                const int64_t ab = abstractDijkstra(H, L, s, t);
                check(ab == int64_t(p->cost), at + " abstract A* equals abstract Dijkstra (" + std::to_string(ab) + " vs " + std::to_string(p->cost) + ")");
                check(w && w->found && pathCost(H, L, *w, at + " weighted", &st.linkSteps) == int64_t(w->cost) && int64_t(w->cost) * 64 <= ab * 65,
                      at + " weighted A* valid and within 1/64 of the abstract optimum");
                if (w && w->found) { st.weightedSum += double(w->cost) / double(ab); ++st.weighted; }
                if (opt > 0) { const double ratio = double(c) / double(opt); st.worst = std::max(st.worst, ratio); st.sum += ratio; ++st.compared; }
                ++st.routes;
            }
        }
        // a disabled link is never used: switch every link off -> paths equal the no-link run
        GridLinks off = links;
        for (uint32_t l = 0; l < off.linkCount(); ++l) off.setEnabled(l, false);
        for (int q = 0; q < 5; ++q) {
            const NavVoxel s = voxelOf(openCell()), t = voxelOf(openCell());
            const auto a = H.findPath(s, t, &off), b = H.findPath(s, t, nullptr);
            check(a && b && a->found == b->found && a->cost == b->cost, "disabled links unused " + std::to_string(sc));
        }
    }
}

void testLinksAcrossWall() {
    // a solid wall cuts the volume; only a link crosses it
    VolumeGrid g; g.nx = 24; g.ny = 16; g.nz = 16; g.blocked.assign(size_t(g.nx) * g.ny * g.nz, 0);
    for (int32_t z = 0; z < g.nz; ++z) for (int32_t y = 0; y < g.ny; ++y) g.blocked[g.index(12, y, z)] = 1;
    const SparseNavVolume v = sparseNavFromGrid(g);
    const std::vector<NavVoxel> anchors{{3, 3, 3}, {20, 12, 12}};
    std::vector<GridLink> ls(1);
    ls[0].from = 0; ls[0].to = 1; ls[0].cost = 30;
    GridLinks links(2, ls);
    SparseVolumeHierarchy H;
    check(H.build(v, anchors), "wall build");
    const auto none = H.findPath({1, 1, 1}, {22, 14, 14});
    check(none && !none->found, "wall blocks without links");
    const auto p = H.findPath({1, 1, 1}, {22, 14, 14}, &links);
    size_t steps = 0;
    check(p && p->found && pathCost(H, &links, *p, "wall", &steps) == int64_t(p->cost) && steps == 1, "link crosses the wall");
    const auto back = H.findPath({22, 14, 14}, {1, 1, 1}, &links);
    check(back && !back->found, "one-way link");
    links.setEnabled(0, false);
    const auto offp = H.findPath({1, 1, 1}, {22, 14, 14}, &links);
    check(offp && !offp->found, "disabled link");
    check(!H.findPath({1, 1, 1}, {12, 3, 3}, &links), "solid goal");
    check(!H.build(v, {{3, 3, 3}, {3, 3, 3}}), "duplicate anchors rejected");
    check(!H.build(v, {{30, 3, 3}}), "anchor outside rejected");
}

void testIncremental() {
    // three scenes, 18 voxels high: the same edit modes and brick-boundary sizes as before at about half the
    // build cost (the Mac quick gate runs this test in Debug under Rosetta, where the old four scenes neared 240 s)
    for (uint32_t sc = 0; sc < 3; ++sc) {
        Rng r{5000 + sc};
        VolumeGrid g = randomGrid(r, 33 + int32_t(sc) * 4, 18, 21 + int32_t(sc) * 2, 22);
        const std::vector<NavVoxel> anchors{{17, 9, 10}, {30, 14, 3}};
        SparseVolumeHierarchy H;
        H.build(sparseNavFromGrid(g), anchors);
        for (int edit = 0; edit < 6; ++edit) {
            // edit: flip voxels in one or two bricks; sometimes clear or fill a whole brick
            const int32_t bx = int32_t(r.next() % uint32_t((g.nx + 7) / 8)), by = int32_t(r.next() % uint32_t((g.ny + 7) / 8)), bz = int32_t(r.next() % uint32_t((g.nz + 7) / 8));
            const int mode = edit % 3;
            for (int32_t z = bz * 8; z < std::min(g.nz, bz * 8 + 8); ++z) for (int32_t y = by * 8; y < std::min(g.ny, by * 8 + 8); ++y)
                for (int32_t x = bx * 8; x < std::min(g.nx, bx * 8 + 8); ++x) {
                    auto& c = g.blocked[g.index(x, y, z)];
                    c = mode == 0 ? uint8_t(r.next() % 3 == 0) : mode == 1 ? uint8_t(0) : uint8_t(r.next() % 9 != 0);
                }
            if (edit % 2) g.blocked[g.index(int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz)))] ^= 1;
            const SparseNavVolume nv = sparseNavFromGrid(g);
            const auto changed = sparseNavChangedBricks(H.volume(), nv);
            const size_t before = H.clusters().size();
            H.update(nv, changed);
            SparseVolumeHierarchy F;
            F.build(nv, anchors);
            check(H.digest() == F.digest() && H.clusters() == F.clusters(), "incremental equals rebuild scene " + std::to_string(sc) + " edit " + std::to_string(edit));
            (void)before;
            for (int q = 0; q < 6; ++q) {
                NavVoxel s{}, t{};
                do s = {int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz))}; while (nv.solid(s));
                do t = {int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz))}; while (nv.solid(t));
                const auto a = H.findPath(s, t), b = F.findPath(s, t);
                check(a && b && a->found == b->found && a->cost == b->cost && a->voxels == b->voxels, "incremental queries equal rebuild");
            }
        }
    }
}

// Big sparse volumes: build cost follows the stored bricks, queries cross open space in closed form.
void testBig() {
    Rng r{9001};
    // open air 4096^3 with a few obstacle bricks (mixed and solid) and a wall-like slab
    std::vector<std::pair<NavVoxel, uint32_t>> solidVox;   // per brick key, generate masks via a dense 8^3 grid
    SparseNavVolume v;
    v.lo = {0, 0, 0}; v.hi = {4096, 4096, 4096}; v.backgroundSolid = false;
    std::vector<NavVoxel> keys;
    for (int k = 0; k < 60; ++k) keys.push_back({int32_t(r.next() % 512), int32_t(r.next() % 512), int32_t(r.next() % 512)});
    for (int32_t y = 0; y < 6; ++y) for (int32_t z = 0; z < 6; ++z) keys.push_back({250, 250 + y, 250 + z});   // a slab of solid bricks
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    for (const NavVoxel& k : keys) {
        std::array<uint32_t, kNavBrickMaskWords> m{};
        const bool slab = k[0] == 250;
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if (slab || r.next() % 3 == 0) m[l >> 5] |= 1u << (l & 31u);
        sparse_nav_detail::appendBrick(v, k, m);
    }
    SparseVolumeHierarchy H;
    auto t0 = std::chrono::steady_clock::now();
    H.build(v);
    const double buildMs = msSince(t0);
    std::printf("  4096^3 open air, %zu stored bricks: %zu cached clusters, build %.1f ms\n", v.keys.size(), H.clusters().size(), buildMs);
    check(H.clusters().size() <= v.keys.size() * 27, "cached clusters bounded by stored bricks");
    struct Q { NavVoxel s, t; const char* what; };
    const std::vector<Q> qs{{{1990, 2030, 2010}, {2050, 2010, 2040}, "around the slab (~60 voxels)"},
                            {{1900, 2001, 2003}, {2150, 2070, 2100}, "through the slab region (~250 voxels)"},
                            {{100, 200, 300}, {1100, 900, 700}, "open space (~1000 voxels)"},
                            {{5, 7, 11}, {4090, 4080, 4070}, "corner to corner (~4090 voxels)"},
                            {{1900, 1950, 2000}, {2400, 2300, 2200}, "open air past the obstacles (~500 voxels)"}};
    for (const auto& q : qs) {
        t0 = std::chrono::steady_clock::now();
        const auto p = H.findPath(q.s, q.t);
        const double ms = msSince(t0);
        const bool ok = p && p->found;
        check(ok, std::string("big query ") + q.what);
        if (!ok) continue;
        const int64_t c = pathCost(H, nullptr, *p, q.what);
        const uint32_t lb = sparse_hier_detail::octile(q.s, q.t);
        check(c == int64_t(p->cost) && p->cost >= lb, std::string("big path valid ") + q.what);
        std::printf("  query %s: cost %u (octile bound %u, ratio %.4f), %u abstract expansions, %zu abstract nodes, %zu voxels, %.2f ms\n", q.what,
                    p->cost, lb, double(p->cost) / double(lb), p->expanded, p->abstract.size(), p->voxels.size(), ms);
        check(ms < 20000.0, "big query time");
        t0 = std::chrono::steady_clock::now();
        const auto e = H.findPath(q.s, q.t, nullptr, SparseVolumeHierarchy::kDefaultMaxExpanded, 0);
        const double ems = msSince(t0);
        if (e && e->found) std::printf("    plain A* (inflateShift 0): cost %u, %u expansions, %.2f ms\n", e->cost, e->expanded, ems);
    }
    // rock 4096^3 with a carved tunnel of free bricks: clusters = the tunnel only
    SparseNavVolume cave;
    cave.lo = {0, 0, 0}; cave.hi = {4096, 4096, 4096}; cave.backgroundSolid = true;
    std::vector<std::pair<NavVoxel, std::array<uint32_t, kNavBrickMaskWords>>> tb;
    for (int32_t x = 100; x < 160; ++x) {
        std::array<uint32_t, kNavBrickMaskWords> m{};
        if (x % 10 == 5) for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if (l % 64 >= 16) m[l >> 5] |= 1u << (l & 31u);   // a narrowing
        tb.push_back({{x, 300, 300}, m});
    }
    for (int32_t y = 301; y < 330; ++y) tb.push_back({{159, y, 300}, {}});
    std::sort(tb.begin(), tb.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [k, m] : tb) sparse_nav_detail::appendBrick(cave, k, m);
    SparseVolumeHierarchy C;
    t0 = std::chrono::steady_clock::now();
    C.build(cave);
    const double caveBuild = msSince(t0);
    t0 = std::chrono::steady_clock::now();
    const auto p = C.findPath({803, 2403, 2404}, {1275, 2635, 2405});
    const double caveMs = msSince(t0);
    check(p && p->found && pathCost(C, nullptr, *p, "cave") == int64_t(p->cost), "cave tunnel path");
    check(C.clusters().size() == cave.keys.size(), "cave clusters = tunnel bricks");
    if (p) std::printf("  4096^3 rock, %zu tunnel bricks: build %.1f ms, query cost %u, %u expansions, %zu voxels, %.2f ms\n", cave.keys.size(), caveBuild,
                       p->cost, p->expanded, p->voxels.size(), caveMs);
}
} // namespace

int main() {
    testAdapters();
    SceneStats st;
    testDenseScenes(st);
    testLinksAcrossWall();
    testIncremental();
    testBig();
    std::printf("  dense scenes: %zu routes, %zu unreachable, %zu link steps; weighted (default) / exact abstract cost mean %.5f\n", st.routes, st.unreachable,
                st.linkSteps, st.weighted ? st.weightedSum / double(st.weighted) : 1.0);
    check(st.linkSteps > 0 && st.unreachable > 0, "coverage: link steps and unreachable queries");
    if (failures) { std::printf("nav sparse hierarchy: %d failures\n", failures); return 1; }
    std::printf("nav sparse hierarchy PASS (%zu routes valid, refined cost = abstract optimum, reachability = dense Dijkstra; %zu unreachable; %zu link steps; "
                "cost / optimum mean %.4f worst %.4f)\n", st.routes, st.unreachable, st.linkSteps, st.compared ? st.sum / double(st.compared) : 1.0, st.worst);
    return 0;
}
