#pragma once
#include "engine/data/Json.h"
#include "engine/render/GeometryClipmapCoverage.h"
#include <optional>

namespace aiverse::world {
inline constexpr char geometryClipmapKey[] = "terraweaveGeometryClipmap";
struct GeometryClipmapManifest {
    render::GeometryClipmapSettings topology;
    render::GeometryClipmapRouteMode mode = render::GeometryClipmapRouteMode::Auto;
};

inline std::optional<GeometryClipmapManifest> geometryClipmapFromManifest(const Json& manifest) {
    if (!manifest.has(geometryClipmapKey)) return {};
    const auto& block = manifest[geometryClipmapKey];
    if (!block.isObject()) throw JsonError("terraweaveGeometryClipmap must be an object");
    GeometryClipmapManifest result;
    const auto integer = [&](const char* name, uint32_t fallback) -> uint32_t {
        if (!block.has(name)) return fallback;
        const auto& value = block[name];
        if (!value.isNumber() || q16(value.fx()) % kQ16One || value.integer() < 1 || value.integer() > UINT32_MAX)
            throw JsonError(std::string("invalid clipmap integer: ") + name);
        return static_cast<uint32_t>(value.integer());
    };
    auto& grid = result.topology;
    grid.quarterCells = integer("quarterCells", grid.quarterCells);
    grid.levels = integer("levels", grid.levels);
    grid.baseSpacingCm = integer("baseSpacingCm", grid.baseSpacingCm);
    render::validateGeometryClipmapSettings(grid);
    if (block.has("mode")) {
        const auto mode = block.getStr("mode");
        if (mode == "disabled") result.mode = render::GeometryClipmapRouteMode::Disabled;
        else if (mode == "preferClipmap") result.mode = render::GeometryClipmapRouteMode::PreferClipmap;
        else if (mode != "auto") throw JsonError("invalid clipmap mode");
    }
    return result;
}
} // namespace aiverse::world
