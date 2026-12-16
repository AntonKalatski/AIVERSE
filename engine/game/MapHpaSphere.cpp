// Hierarchical pathfinding (HPA*) on cube-sphere bodies; the planet counterpart of MapHpa.cpp (same costs,
// entrance rule and refinement), on the stacked face rows of the planet MapGrid (Surface.h).
//
// Topology (static per map, shared): every face of a body is cut into kC x kC clusters, the last row / column
// partial when faceSize is not a multiple of kC. A cluster is a plain rect of grid cells (a face's rows are
// contiguous in the grid). Two clusters share a border when an orthogonal step joins them; across a face seam
// that step comes from the surface's neighbour table, so seams are handled in both directions and wherever the
// adjacent face's coordinates run reversed. At a cube corner only orthogonal steps exist between the three
// faces (the diagonal through the vertex does not), so a corner cell simply has two seam pairs, one per face.
// Bodies never share a border (no edges between bodies; transit is separate).
// Graphs (one per path layer, incl. slope classes) are pure functions of the grid: rebuilt per dirty cluster,
// with the borders of a dirty cluster and the clusters on their other side, so lockstep peers always agree.
// The borders, graph and abstract route are NAV (engine/nav/CellClusterHpa.h); this file tiles the faces into
// clusters, binds the surface's neighbours and step rules and refines routes with A*.
#include "engine/nav/MapGrid.h"
#include "engine/core/FixedMath.h"
#include <algorithm>

namespace aiverse::game {

namespace {
std::shared_ptr<const SphereHpaTopo> buildTopo(const Surface& S) {
    auto T = std::make_shared<SphereHpaTopo>();
    const int k = SphereHpaTopo::kC, W = S.W;
    T->clusterOfCell.assign(size_t(S.W) * size_t(S.H), -1);
    for (size_t bi = 0; bi < S.bodies.size(); ++bi) {
        T->bodyFirst.push_back(int32_t(T->clusters.size()));
        const BodyDef& b = S.bodies[bi];
        if (!b.hasSurface()) continue;
        const int N = b.faceSize, tiles = (N + k - 1) / k;
        for (int f = 0; f < 6; ++f)
            for (int ty = 0; ty < tiles; ++ty)
                for (int tx = 0; tx < tiles; ++tx) {
                    SphereHpaTopo::Cluster c;
                    c.body = int(bi);
                    c.gx0 = tx * k; c.gy0 = b.rowBase + f * N + ty * k;
                    c.cw = std::min(k, N - tx * k); c.ch = std::min(k, N - ty * k);
                    const int id = int(T->clusters.size());
                    for (int y = 0; y < c.ch; ++y)
                        for (int x = 0; x < c.cw; ++x) T->clusterOfCell[size_t((c.gy0 + y) * W + c.gx0 + x)] = id;
                    T->clusters.push_back(c);
                }
    }
    T->bodyFirst.push_back(int32_t(T->clusters.size()));
    nav::cellClusterTopoBorders(*T, W, [&](int cell, int dir) { return S.neighbor(cell, dir); });   // dir: +x, -x, +y, -y
    return T;
}

uint32_t chordHeur(const Surface& S, int c, Vec3 goalDir, Real hk) {
    return uint32_t(((S.cellDir(c) - goalDir).length() * hk).floorInt());
}
} // namespace

bool MapGrid::sphereHpaBody(int body) const {
    if (!surf || body < 0 || size_t(body) >= surf->bodies.size()) return false;
    const BodyDef& b = surf->bodies[size_t(body)];
    return b.hasSurface() && int64_t(6) * b.faceSize * b.faceSize >= sphereHpaMinCells;
}

SphereHpaGraph& MapGrid::hpaSphereFor(uint8_t layer) {
    if (!sphereTopo_) sphereTopo_ = buildTopo(*surf);
    for (auto& G : sphereHpa_) if (G.layer == layer) return G;
    SphereHpaGraph G;
    G.init(*sphereTopo_, layer);   // built lazily, per active body (refresh skips bodies below the threshold)
    sphereHpa_.push_back(std::move(G));
    return sphereHpa_.back();
}

void MapGrid::prepareHpaSphere(uint8_t layer) {
    if (!surf) return;
    bool any = false;
    for (size_t b = 0; b < surf->bodies.size(); ++b) any |= sphereHpaBody(int(b));
    if (any) hpaSphereRefresh(hpaSphereFor(layer));
}

void MapGrid::markSphereDirty(int cell) {
    if (!sphereTopo_ || cell < 0 || size_t(cell) >= sphereTopo_->clusterOfCell.size()) return;
    const int32_t c = sphereTopo_->clusterOfCell[size_t(cell)];
    if (c < 0) return;
    for (auto& G : sphereHpa_) { G.dirty[size_t(c)] = 1; G.anyDirty = true; }
}

void MapGrid::hpaSphereRefresh(SphereHpaGraph& G) {
    const uint8_t layer = G.layer;
    nav::cellClusterHpaRefresh(G, *sphereTopo_, w, [&](int body) { return sphereHpaBody(body); },
        [&](int a, int b) { return passable(a % w, a / w, layer) && canStep(a % w, a / w, b % w, b / w, layer) && canStep(b % w, b / w, a % w, a / w, layer); },
        [&](int cell, int k) { return surf->neighbor(cell, k); }, [&](int cell, int k) { return canMoveDir(cell, k, layer); });
}

bool MapGrid::hpaPathSphere(int sc, int gc, uint8_t layer, std::vector<int>& cells) {
    SphereHpaGraph& G = hpaSphereFor(layer);
    hpaSphereRefresh(G);
    const SphereHpaTopo& T = *sphereTopo_;
    const int cs = T.clusterOfCell[size_t(sc)], cg = T.clusterOfCell[size_t(gc)];
    if (cs < 0 || cg < 0 || cs == cg || T.clusters[size_t(cs)].body != T.clusters[size_t(cg)].body) return false;
    const int N = surf->cubeOf(T.clusters[size_t(cs)].body).faceSize();
    const Vec3 gd = surf->cellDir(gc);
    const Real hk = Real::fromInt(9 * 4 * N) / spatial::kFxTwoPi;   // same heuristic as astarSphere
    std::vector<int> way;
    if (!nav::cellClusterHpaRoute(G, T, w, sc, gc, [&](int cell, int k) { return surf->neighbor(cell, k); },
                                  [&](int cell, int k) { return canMoveDir(cell, k, layer); },
                                  [&](int cell) { return chordHeur(*surf, cell, gd, hk); }, way)) return false;
    // refine: A* between consecutive waypoints (inside or next to one cluster, so each search stays small)
    cells.clear();
    cells.push_back(way[0]);
    std::vector<int> seg;
    const int k = SphereHpaTopo::kC;
    for (size_t i = 0; i + 1 < way.size(); ++i) {
        const int a = way[i], b = way[i + 1];
        bool adjacent = a == b;
        for (int n = 0; n < 8 && !adjacent; ++n) adjacent = surf->neighbor(a, n) == b && canMoveDir(a, n, layer);
        if (adjacent) { if (a != b) cells.push_back(b); continue; }
        seg.clear();
        if (!astarSphere(a, b, layer, 4 * k * k, seg) || seg.empty() || seg.back() != b) return false;
        cells.insert(cells.end(), seg.begin() + 1, seg.end());
    }
    return true;
}

uint64_t MapGrid::hpaSphereDigest(uint8_t layer) {
    SphereHpaGraph& G = hpaSphereFor(layer);
    hpaSphereRefresh(G);
    return nav::cellClusterHpaDigest(G);
}

bool MapGrid::sphereCellPath(int s, int g, uint8_t layer, bool hpa, std::vector<int>& cells, int maxNodes) {
    cells.clear();
    if (!surf || s < 0 || g < 0) return false;
    if (hpa && hpaPathSphere(s, g, layer, cells)) return true;
    if (hpa && sphereTopo_ && sphereTopo_->clusterOfCell[size_t(s)] != sphereTopo_->clusterOfCell[size_t(g)]) return false;
    cells.clear();
    return astarSphere(s, g, layer, maxNodes, cells);
}

} // namespace aiverse::game
