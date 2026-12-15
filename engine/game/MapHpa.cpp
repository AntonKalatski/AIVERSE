// Hierarchical pathfinding (HPA*) for big maps: the graph and the abstract route are NAV (engine/nav/CellHpa.h); this
// file binds them to the grid's step rules and refines routes with A*. The graph is a pure function of the grid
// (clusters are rebuilt from the current cells whenever something marked them dirty), so lockstep peers agree on every
// route no matter which queries each of them ran before. Integer costs (10 straight / 14 diagonal).
#include "engine/nav/MapGrid.h"
#include <algorithm>
#include <cstdlib>

namespace aiverse::game {

HpaGraph& MapGrid::hpaFor(uint8_t layer) {
    for (auto& G : hpa_) if (G.layer == layer) return G;
    HpaGraph G;
    G.init(w, h, layer);
    hpa_.push_back(std::move(G));
    return hpa_.back();
}

void MapGrid::hpaRefresh(HpaGraph& G) {
    if (!G.anyDirty) return;
    const auto workStart=pathWorkStart();
    const uint8_t layer = G.layer;
    if(pathTelemetryEnabled_){pathTelemetry_.lastHpaClusterIds.clear();pathTelemetry_.lastHpaLayer=layer;}
    const size_t rebuilt = nav::cellHpaRefresh(G, w, h,
        [&](int x, int y, int nx, int ny) { return passable(x, y, layer) && stepOk(x, y, nx, ny, layer) && stepOk(nx, ny, x, y, layer); },
        [&](int x, int y) { return passable(x, y, layer); },
        [&](int x, int y, int nx, int ny) { return stepAllowed(x, y, nx, ny, layer); },
        [&](int c) { if(pathTelemetryEnabled_&&pathTelemetry_.lastHpaClusterIds.size()<128)pathTelemetry_.lastHpaClusterIds.push_back(c); });
    recordPathWork(pathTelemetry_.flatHpa,rebuilt,workStart);
}

bool MapGrid::hpaPath(int sx, int sy, int gx, int gy, uint8_t layer, std::vector<int>& cells) {
    std::vector<int> way;
    if (!hpaRoute(sx, sy, gx, gy, layer, way)) return false;
    const int k = HpaGraph::kC;
    // refine: A* between consecutive waypoints (in or next to one cluster, so each search stays small)
    cells.clear();
    cells.push_back(way[0]);
    std::vector<int> seg;
    for (size_t i = 0; i + 1 < way.size(); ++i) {
        int a = way[i], b = way[i + 1];
        if (std::max(std::abs(a % w - b % w), std::abs(a / w - b / w)) <= 1) { cells.push_back(b); continue; }
        seg.clear();
        if (!astarCells(a % w, a / w, b % w, b / w, layer, 4 * k * k, seg)) return false;
        cells.insert(cells.end(), seg.begin() + 1, seg.end());
    }
    return true;
}

// Abstract HPA* route: start cell, entrance cells..., goal cell (consecutive cells share a cluster or a border step).
bool MapGrid::hpaRoute(int sx, int sy, int gx, int gy, uint8_t layer, std::vector<int>& way) {
    HpaGraph& G = hpaFor(layer);
    hpaRefresh(G);
    return nav::cellHpaRoute(G, w, h, sx, sy, gx, gy, [&](int x, int y) { return passable(x, y, layer); },
                             [&](int x, int y, int nx, int ny) { return stepAllowed(x, y, nx, ny, layer); }, way);
}

} // namespace aiverse::game
