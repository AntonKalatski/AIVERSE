#pragma once
// GPU-TWIN: exempt — package the existing CPU/GPU L1 result in the map bake format.
// One map-wide probe, expressed in world axes. No lighting engine state is changed.
#include "engine/bake/LightmapData.h"
#include <array>
#include <cmath>
#include <stdexcept>

namespace aiverse::render::splat {

inline bake::LightmapData splatLightBake(const std::array<float, 12>& coefficients, const float at[3]) {
    for (float value : coefficients)
        if (!std::isfinite(value) || std::abs(value) > 65504.0f)
            throw std::invalid_argument("scan lighting exceeds the half precision probe range");
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(at[i])) throw std::invalid_argument("invalid scan probe position");
    bake::LightmapData data;
    data.mode = bake::BakedMode::Indirect;
    auto& grid = data.probes;
    grid.nx = grid.ny = grid.nz = 1;
    grid.origin = {at[0], at[1], at[2]};
    grid.coeffs.assign(coefficients.begin(), coefficients.end());
    data.statsJson = R"({"probes":1,"pages":0,"regions":0,"texels":0,"triangles":0})";
    data.settingsJson = R"({"source":"splat_light","mode":"indirect"})";
    data.hash = bake::fnv1a(data.settingsJson.data(), data.settingsJson.size());
    data.hash = bake::fnv1a(at, 3 * sizeof(float), data.hash);
    data.hash = bake::fnv1a(coefficients.data(), coefficients.size() * sizeof(float), data.hash);
    return data;
}

} // namespace aiverse::render::splat
