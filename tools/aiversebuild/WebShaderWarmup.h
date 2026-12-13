#pragma once
#include "engine/data/Json.h"
#include <stdexcept>
#include <string>

namespace aiverse::build {
// game.json packaging.targets.web.shaderWarmup, or aiversebuild --shader-warmup (wins), as a CMake variable.
// Default: all (#427). Device measurements: after-first-frame shows the map sooner on phones without
// KHR_parallel_shader_compile but hitches for seconds while programs link; projects that accept that set it.
inline constexpr const char* kWebShaderWarmupDefault="all";
inline std::string webShaderWarmupMode(const Json& game, const std::string& override) {
    std::string mode=kWebShaderWarmupDefault;
    const auto& web=game["packaging"]["targets"]["web"];
    if(web.has("shaderWarmup")){
        if(!web["shaderWarmup"].isString())
            throw std::runtime_error("packaging.targets.web.shaderWarmup: expected all, visible or after-first-frame");
        mode=web["shaderWarmup"].str();
    }
    if(!override.empty())mode=override;
    if(mode!="all"&&mode!="visible"&&mode!="after-first-frame")
        throw std::runtime_error("shader warmup '"+mode+"': expected all, visible or after-first-frame");
    return mode;
}
inline std::string webShaderWarmupCmakeVars(const Json& game, const std::string& override) {
    return " -DAIVERSE_WEB_SHADER_WARMUP="+webShaderWarmupMode(game,override);
}
}
