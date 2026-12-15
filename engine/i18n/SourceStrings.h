// Source keys are read directly from project JSON, including partially authored rules.
#pragma once
#include "engine/data/Json.h"
#include <string>
#include <utility>
#include <vector>

namespace aiverse::game {

std::string mapStem(const std::string& mapFile);

// Every translatable data string of a game as (key, source text), in a stable order: game.json,
// maps, then rules. Used by the aiverse_i18n tool to create/update tables.
struct SourceString { std::string key, text, where; };
std::vector<SourceString> collectSourceStrings(const Json& manifest, const Json& rules,
                                               const std::vector<std::pair<std::string, Json>>& maps);

} // namespace aiverse::game
