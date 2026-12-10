#pragma once
// aiverse_tests helpers: skirmish rules, overlay parse errors.
#include "UnitTests.h"
#include "engine/view/game/GameOverlayData.h"
static inline game::Rules skirmishRules() { return game::loadRules(Json::parseFile(kSkirmish + "/rules.json")); }
static inline std::string overlayError(const game::Rules& R, const char* json) {
    try { game::parseOverlay(R, Json::parse(json)); } catch (const std::exception& e) { return e.what(); }
    return "";
}
static inline bool hasText(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
