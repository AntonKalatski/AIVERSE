// Flow fields (see FlowField in MapGrid.h and docs/nav.md): one integration field per goal area shared by
// every agent heading there. The field and its algorithms are NAV (engine/nav/CellFlowField.h); this file binds the
// grid (MapFlowModel), keeps the field cache and steers. Flat maps and planets alike: neighbours, step legality and
// clusters come from the same sources as A* / HPA* (stepOk / canMoveDir, HpaGraph / SphereHpaGraph), so a field
// descends exactly along legal A* moves, across face seams and cube corners included.
#include "engine/nav/MapGrid.h"
#include <algorithm>
#include <queue>

namespace aiverse::game {

namespace {
constexpr uint32_t kInf = FlowField::kInf;
const int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, kDy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
}

// NAV flow-field model bound to one path layer of the grid.
struct MapFlowModel {
    MapGrid& g;
    uint8_t layer;
    int width() const { return g.w; }
    int clusterCount() const { return g.flowClusterCount(); }
    int clusterOf(int cell) const { return g.flowClusterOf(cell); }
    void clusterRect(int c, int& x0, int& y0, int& cw, int& ch) const { g.flowClusterRect(c, x0, y0, cw, ch); }
    int neighbor(int cell, int k) const { return g.flowNeighbor(cell, k); }
    bool stepInto(int v, int u, bool& diag) const { return g.flowStepInto(v, u, layer, diag); }
    bool stepTo(int cell, int k) const { return g.flowStepTo(cell, k, layer); }
    uint32_t penalty(int cell, int clear) const {   // the A* clearance penalty
        return g.clearance[size_t(cell)] < clear ? 30u * uint32_t(clear - g.clearance[size_t(cell)]) : 0u;
    }
    MapGrid::FlowGraphView graph() { return g.flowGraph(layer); }
    uint32_t crossCost(int cell, int across) const { return (!g.surf && across % g.w != cell % g.w && across / g.w != cell / g.w) ? 14u : 10u; }
    uint32_t clusterChanged(int c) const { return size_t(c) < g.flowClusterStamp_.size() ? g.flowClusterStamp_[size_t(c)] : 0u; }
    uint32_t gridStamp() const { return g.flowStamp_; }
    MapGrid::TelemetryClock::time_point workStart() const { return g.pathWorkStart(); }
    void blockBuilt(MapGrid::TelemetryClock::time_point start) { g.recordPathWork(g.pathTelemetry_.flowCluster, 1, start); }
};

size_t MapGrid::flowBytes() const {
    size_t b = 0;
    for (auto& f : flows_) b += f.bytes();
    return b;
}

// ---------------------------------------------------------------- topology helpers

bool MapGrid::flowHierFor(int cell) const { return surf ? sphereHpaBody(surf->bodyOfCell(cell)) : flatHierarchy(); }

int MapGrid::flowClusterCount() const {
    if (surf) return sphereTopo_ ? int(sphereTopo_->clusters.size()) : 0;
    const int k = HpaGraph::kC;
    return ((w + k - 1) / k) * ((h + k - 1) / k);
}

int MapGrid::flowClusterOf(int cell) const {
    if (cell < 0) return -1;
    if (surf) return sphereTopo_ ? sphereTopo_->clusterOfCell[size_t(cell)] : -1;
    const int k = HpaGraph::kC;
    return ((cell / w) / k) * ((w + k - 1) / k) + (cell % w) / k;
}

void MapGrid::flowClusterRect(int c, int& x0, int& y0, int& cw, int& ch) const {
    if (c < 0) { x0 = 0; y0 = 0; cw = w; ch = h; return; }
    if (surf) { const auto& C = sphereTopo_->clusters[size_t(c)]; x0 = C.gx0; y0 = C.gy0; cw = C.cw; ch = C.ch; return; }
    const int k = HpaGraph::kC, ncx = (w + k - 1) / k;
    x0 = (c % ncx) * k; y0 = (c / ncx) * k; cw = std::min(k, w - x0); ch = std::min(k, h - y0);
}

int MapGrid::flowLocalIndex(int c, int cell) const {
    return nav::cellFlowLocalIndex(MapFlowModel{const_cast<MapGrid&>(*this), 0}, c, cell);
}

int MapGrid::flowNeighbor(int x, int k) const {
    if (surf) return surf->neighbor(x, k);
    const int nx = x % w + kDx[k], ny = x / w + kDy[k];
    return inside(nx, ny) ? index(nx, ny) : -1;
}

bool MapGrid::flowStepTo(int x, int k, uint8_t layer) const {
    if (surf) return canMoveDir(x, k, layer);
    return stepOk(x % w, x / w, x % w + kDx[k], x / w + kDy[k], layer);
}

bool MapGrid::flowStepInto(int v, int u, uint8_t layer, bool& diag) const {
    if (!surf) {
        diag = v % w != u % w && v / w != u / w;
        return stepOk(v % w, v / w, u % w, u / w, layer);
    }
    for (int k = 0; k < 8; ++k)
        if (surf->neighbor(v, k) == u) { diag = k >= 4; return canMoveDir(v, k, layer); }
    return false;
}

bool MapGrid::flowLine(int a, int b, uint8_t layer) const {
    if (surf) return lineWalkableSphere(a, b, layer);
    return lineWalkable(a % w, a / w, b % w, b / w, layer);
}

MapGrid::FlowGraphView MapGrid::flowGraph(uint8_t layer) {
    if (surf) { SphereHpaGraph& G = hpaSphereFor(layer); hpaSphereRefresh(G); return {&G.nodes, &G.partners, &G.dist}; }
    HpaGraph& G = hpaFor(layer);
    hpaRefresh(G);
    return {&G.nodes, &G.partners, &G.dist};
}

void MapGrid::flowTouch(int cell) {
    const int n = flowClusterCount();
    if (n <= 0) return;
    if (int(flowClusterStamp_.size()) != n) flowClusterStamp_.assign(size_t(n), 0);
    const int c = flowClusterOf(cell);
    if (c >= 0) flowClusterStamp_[size_t(c)] = flowStamp_;
}

// ---------------------------------------------------------------- integration

void MapGrid::flowLocal(int c, const std::vector<std::pair<int32_t, uint32_t>>& seeds, uint8_t layer, int clear, std::vector<uint32_t>& val) const {
    nav::cellFlowLocal(MapFlowModel{const_cast<MapGrid&>(*this), layer}, c, seeds, clear, val);   // const use only
}

void MapGrid::flowSeeds(FlowField& f) const {
    f.seeds.clear();
    for (int r = f.radius; r <= f.radius + 6 && f.seeds.empty(); ++r)
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dy * dy > r * r) continue;
                int c = -1;
                if (surf) c = surf->offset(f.goal, dx, dy);
                else if (inside(f.goal % w + dx, f.goal / w + dy)) c = f.goal + dy * w + dx;
                if (c >= 0 && passable(c % w, c / w, f.layer)) f.seeds.push_back(c);
            }
    std::sort(f.seeds.begin(), f.seeds.end());
    f.seeds.erase(std::unique(f.seeds.begin(), f.seeds.end()), f.seeds.end());
}

void MapGrid::flowValidate(FlowField& f) {
    if (f.stamp == flowStamp_) return;
    f.stamp = flowStamp_;
    flowSeeds(f);
    if (!f.hier) { f.built = false; return; }
    flowGraph(f.layer);   // HPA* graph (and the sphere topology) up to date with the grid
    f.dInit = false;
    for (auto& d : f.blockDir) std::fill(d.begin(), d.end(), int8_t(-2));   // neighbours' values may have changed
}

void MapGrid::flowBuildFull(FlowField& f) {
    const auto workStart=pathWorkStart();
    if (f.clear > 0 && clearanceDirty) updateClearance();
    std::vector<std::pair<int32_t, uint32_t>> sd;
    for (int32_t s : f.seeds) sd.push_back({s, 0u});
    flowLocal(-1, sd, f.layer, f.clear, f.value);
    f.dir.assign(f.value.size(), int8_t(-2));
    f.built = true;
    recordPathWork(pathTelemetry_.flowFull,1,workStart);
}

int MapGrid::flowBlock(FlowField& f, int c) {
    MapFlowModel m{*this, f.layer};
    return nav::cellFlowBlock(m, f, c);
}

// ---------------------------------------------------------------- public API

int MapGrid::flowFind(int goalCell, int radius, uint8_t layer, int clear) const {
    for (size_t i = 0; i < flows_.size(); ++i) {
        const FlowField& f = flows_[i];
        if (f.goal == goalCell && f.radius == radius && f.layer == layer && f.clear == (f.hier ? 0 : clear)) return int(i);
    }
    return -1;
}

int MapGrid::flowAcquire(Vec3 goalPos, int radius, uint8_t layer, int clear, uint32_t tick) {
    const int g = cellOf(goalPos);
    if (g < 0) return -1;
    radius = std::clamp(radius, 0, 32);
    const bool hier = flowHierFor(g);
    if (hier) clear = 0;   // HPA* routing has no clearance classes; refinement keeps bodies out of walls
    int fi = flowFind(g, radius, layer, clear);
    if (fi < 0) {
        FlowField f;
        f.goal = g; f.radius = uint8_t(radius); f.layer = layer; f.clear = uint8_t(clear); f.hier = hier; f.stamp = flowStamp_ - 1;
        flows_.push_back(std::move(f));
        fi = int(flows_.size()) - 1;
    }
    FlowField& f = flows_[size_t(fi)];
    f.lastUse = tick;
    flowValidate(f);
    return f.seeds.empty() ? -1 : fi;
}

uint32_t MapGrid::flowValue(int fi, int cell) {
    FlowField& f = flows_[size_t(fi)];
    flowValidate(f);
    if (cell < 0) return kInf;
    if (!f.hier) {
        if (!f.built) flowBuildFull(f);
        return f.value[size_t(cell)];
    }
    if (surf && surf->bodyOfCell(cell) != surf->bodyOfCell(f.goal)) return kInf;
    const int c = flowClusterOf(cell);
    if (c < 0) return kInf;
    const int b = flowBlock(f, c);
    return f.blockVal[size_t(b)][size_t(flowLocalIndex(c, cell))];
}

int MapGrid::flowDir(int fi, int cell) {
    const uint32_t v = flowValue(fi, cell);
    if (v == kInf || v == 0) return -1;
    auto cache = [&]() -> int8_t& {
        FlowField& f = flows_[size_t(fi)];
        if (!f.hier) return f.dir[size_t(cell)];
        const int c = flowClusterOf(cell);
        return f.blockDir[size_t(f.blockOf[size_t(c)])][size_t(flowLocalIndex(c, cell))];
    };
    if (cache() != -2) return cache();
    const uint8_t layer = flows_[size_t(fi)].layer;
    const int clear = flows_[size_t(fi)].clear;
    const int best = nav::cellFlowDescent(MapFlowModel{*this, layer}, cell, v, clear, [&](int n) { return flowValue(fi, n); });
    flowValue(fi, cell);   // make sure this cell's block exists again (neighbour lookups may have added blocks)
    cache() = int8_t(best);
    return best;
}

bool MapGrid::flowSteer(int fi, Vec3 from, Vec3 goalPos, std::vector<Vec3>& out, bool& arrived) {
    out.clear();
    arrived = false;
    const int s = cellOf(from);
    if (s < 0) return false;
    const uint32_t v = flowValue(fi, s);
    if (v == kInf) return false;
    if (v == 0) { arrived = true; return true; }
    const uint8_t layer = flows_[size_t(fi)].layer;
    const int g = flows_[size_t(fi)].goal;
    // straight line to the goal when it is close and clear (the field's own descent bends at cell centres)
    const Real cs = surf ? surf->cellSize(surf->bodyOfCell(s)) : Real::fromInt(1);
    if (passable(g % w, g / w, layer) && (centerOf(s) - centerOf(g)).length() <= cs * 48 && flowLine(s, g, layer)) { out.push_back(goalPos); return true; }
    std::vector<int> cells{s};
    int cur = s;
    for (int i = 0; i < 40; ++i) {
        const int k = flowDir(fi, cur);
        if (k < 0) break;
        cur = flowNeighbor(cur, k);
        cells.push_back(cur);
        if (flowValue(fi, cur) == 0) break;
    }
    if (cells.size() < 2) return false;
    // farthest visible descent cell: doubling then bisection (a few line tests instead of one per cell)
    size_t ok = 1, lo = 1, hi = cells.size() - 1;
    for (size_t step = 4; ; step *= 2) {
        const size_t j = std::min(hi, step);
        if (!flowLine(s, cells[j], layer)) { hi = j; break; }
        ok = lo = j;
        if (j == hi) { hi = j + 1; break; }
    }
    while (hi - lo > 1) { const size_t mid = (lo + hi) / 2; if (flowLine(s, cells[mid], layer)) ok = lo = mid; else hi = mid; }
    out.push_back(centerOf(cells[ok]));
    return true;
}

void MapGrid::flowHousekeeping() {
    while (int(flows_.size()) > flowMaxFields || flowBytes() > flowBudgetBytes) {
        int victim = -1;
        for (size_t i = 0; i < flows_.size(); ++i)
            if (flows_[i].refs == 0 && (victim < 0 || flows_[i].lastUse < flows_[size_t(victim)].lastUse)) victim = int(i);
        if (victim < 0) break;
        flows_.erase(flows_.begin() + victim);
    }
}

int64_t MapGrid::astarCellCost(int s, int g, uint8_t layer, std::vector<int>* cellsOut) {
    std::vector<int> cells;
    bool found;
    if (surf) found = astarSphere(s, g, layer, 1 << 30, cells);
    else found = astarCells(s % w, s / w, g % w, g / w, layer, 1 << 30, cells);
    if (!found || cells.empty() || cells.back() != g) return -1;
    int64_t cost = 0;
    for (size_t i = 1; i < cells.size(); ++i) {
        const int a = cells[i - 1], b = cells[i];
        bool diag = false;
        if (!flowStepInto(a, b, layer, diag)) return -1;
        cost += diag ? 14 : 10;
    }
    if (cellsOut) *cellsOut = cells;
    return cost;
}

} // namespace aiverse::game
