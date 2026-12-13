// Flat-map line of sight of the vision reference (Vision.cpp visionFlatRef), moved here unchanged so the reference,
// tools and the GPU twin (engine/game/GpuVision.h) share one definition. Heights are integers in 1/64 units
// (corner sums); occ = ground + dynamic blockers per cell, x fastest.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace aiverse::game {

// March the cells between the eye cell (cx, cy) and the target cell (x, y): hidden if a sample's occlusion height
// rises above the straight sight line from eye to tgt. Sample cells are rounded half away from zero.
inline bool visionFlatLineOfSight(const int64_t* occ, int W, int cx, int cy, int x, int y, int64_t eye, int64_t tgt) {
    const int dx = x - cx, dy = y - cy;
    const int k = std::max(std::abs(dx), std::abs(dy));
    for (int st = 1; st < k; ++st) {
        int sx = cx + (dx * st * 2 + (dx >= 0 ? k : -k)) / (2 * k), sy = cy + (dy * st * 2 + (dy >= 0 ? k : -k)) / (2 * k);
        if (occ[size_t(sy * W + sx)] * k > eye * (k - st) + tgt * st) return false;
    }
    return true;
}

// One viewer of a vision pass. Mode 0: line of sight (eye = ground at the eye cell + eye heights, targets at
// base + targetUp); the eye cell must be inside the map, as in the reference. Mode 1: level rule (cells whose cliff level is above eye are hidden).
struct VisionFlatViewer {
    int32_t cx = 0, cy = 0, r = 0;
    int64_t eye = 0;
    uint32_t mode = 0;
};

// The cells one viewer sees, as the reference visits them: box (2r+1)^2 rows from (cx - r, cy - r), 1 = seen
// (inside the map, inside the sight ellipse dx^2 + e2 dy^2 <= r^2, visible). r < 0 gives an empty box.
inline void visionFlatViewerCells(const int64_t* occ, const int64_t* base, const int8_t* level, int W, int H, int e2,
                                  int64_t targetUp, const VisionFlatViewer& v, std::vector<uint8_t>& out) {
    out.clear();
    if (v.r < 0) return;
    const int side = 2 * v.r + 1;
    out.assign(size_t(side) * size_t(side), 0);
    for (int y = std::max(0, v.cy - v.r); y <= std::min(H - 1, v.cy + v.r); ++y)
        for (int x = std::max(0, v.cx - v.r); x <= std::min(W - 1, v.cx + v.r); ++x) {
            const int dx = x - v.cx, dy = y - v.cy;
            if (dx * dx + dy * dy * e2 > v.r * v.r) continue;
            const size_t i = size_t(y * W + x);
            const bool seen = v.mode == 0 ? visionFlatLineOfSight(occ, W, v.cx, v.cy, x, y, v.eye, base[i] + targetUp)
                                          : int64_t(level[i]) <= v.eye;
            out[size_t(dy + v.r) * size_t(side) + size_t(dx + v.r)] = seen ? 1 : 0;
        }
}

} // namespace aiverse::game
