#pragma once
#include <cstdlib>
#include <string_view>

namespace aiverse::game {
// GPU-TWIN: exempt — optional process setting read during model preparation.
// Absent overrides preserve the project's independent screen and distance rules.
inline float modelLodOverride(float fallback) {
    const char* value = std::getenv("AIVERSE_MODEL_LOD");
    const std::string_view tier = value ? value : "";
    if (tier == "low") return .5f;
    if (tier == "medium") return .75f;
    if (tier == "high") return 1.f;
    return fallback;
}
} // namespace aiverse::game
