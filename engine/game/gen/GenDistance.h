// Capped 8-neighbour distance from every cell to the nearest source cell (src != 0) on a w x h grid, the
// terrain stage's water distance (moved out of GenTerrain.cpp unchanged). Integer only, deterministic.
// GPU twin: GpuGenDistance in engine/game/gen/GpuGen.h (the result is the unique min(cap, chessboard
// distance), so cap min-relaxation passes reproduce the BFS exactly).
#pragma once
#include <cstdint>
#include <queue>
#include <vector>

namespace aiverse::gen {

inline std::vector<int32_t> distanceToSources(int w, int h, const std::vector<uint8_t>& src, int cap) {
    std::vector<int32_t> d(size_t(w * h), cap);
    std::queue<int> q;
    for (int i = 0; i < w * h; ++i) if (src[size_t(i)]) { d[size_t(i)] = 0; q.push(i); }
    while (!q.empty()) {
        int i = q.front(); q.pop();
        if (d[size_t(i)] >= cap) continue;
        int x = i % w, y = i / w;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                int j = ny * w + nx;
                if (d[size_t(j)] > d[size_t(i)] + 1) { d[size_t(j)] = d[size_t(i)] + 1; q.push(j); }
            }
    }
    return d;
}

} // namespace aiverse::gen
