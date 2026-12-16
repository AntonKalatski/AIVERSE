// Localized names for unit game data. Presentation only: apply to the client's display copy of
// Rules, never to the Rules the simulation runs on (names are not hashed, but keep the sim clean).
//
// Key scheme (no changes to rules.json needed; the "name" in data is the source-language text):
//   game.name                    game.json "name"
//   map.<stem>.title             game.json maps[].title   (stem: "maps/valley.json" -> "valley")
//   map.<stem>.name              map "name"
//   map.<stem>.player.<n>        map players[n-1].name
//   resource.<id> | type.<id> | tech.<id> | faction.<id> | ability.<id>
// A data name written as "@some.key" is looked up under that key instead.
#pragma once
#include "GameData.h"
#include "engine/i18n/Localization.h"
#include "engine/i18n/SourceStrings.h"

namespace aiverse::game {

// Replaces every name in `rules` with its translation (or resolves "@key" names).
void localizeRules(Rules& rules, const i18n::Localization& loc);

std::string localizedPlayerName(const i18n::Localization& loc, const std::string& mapFile, size_t index,
                                const std::string& dataName);

} // namespace aiverse::game
