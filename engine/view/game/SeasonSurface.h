// PHYSIS snow and ice of a frame for the game view (terrain.cover "level": "physis"): a copy of the climate
// grid's Surface.snowpack and Surface.ice made in sceneFromSim. Plain data; no simulation types.
#pragma once
#include <cstddef>
#include <vector>

namespace aiverse::game {

// PHYSIS snow and ice of a frame, copied from the simulation (GameScene::seasonSurface): the climate grid,
// cell (i, j) covering world [x0 + i x cellSize, x0 + (i + 1) x cellSize) (z alike), per cell Surface.snowpack
// (metres SWE) and Surface.ice (0..1), row-major. Grids over 256 cells a side are sampled every n-th cell.
// Empty without PHYSIS.
struct SeasonSurface {
    float x0 = 0, z0 = 0, cellSize = 1;
    int width = 0, height = 0;
    std::vector<float> snowpack, ice;
    bool empty() const { return width <= 0 || height <= 0 || snowpack.size() != size_t(width) * size_t(height); }
    float meanSnow() const { return mean(snowpack); }
    float meanIce() const { return mean(ice); }
    // bilinear between cell centres, clamped at the grid edge; 0 without a grid
    float snowAt(float x, float z) const { return at(snowpack, x, z); }
    float iceAt(float x, float z) const { return at(ice, x, z); }
    float mean(const std::vector<float>& v) const;
    float at(const std::vector<float>& v, float x, float z) const;
};

} // namespace aiverse::game
