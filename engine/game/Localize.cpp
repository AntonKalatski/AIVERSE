#include "Localize.h"

namespace aiverse::game {

static void localize(std::string& name, const std::string& key, const i18n::Localization& loc) {
    if (name.size() > 1 && name[0] == '@') name = loc.text(name);
    else name = loc.trOr(key, name);
}

void localizeRules(Rules& rules, const i18n::Localization& loc) {
    for (auto& r : rules.resources) localize(r.name, "resource." + r.id, loc);
    for (auto& t : rules.types) {
        localize(t.name, "type." + t.id, loc);
        for (auto& a : t.abilities) localize(a.name, "ability." + a.id, loc);
    }
    for (auto& t : rules.techs) localize(t.name, "tech." + t.id, loc);
    for (auto& f : rules.factions) localize(f.name, "faction." + f.id, loc);
}

std::string localizedPlayerName(const i18n::Localization& loc, const std::string& mapFile, size_t index,
                                const std::string& dataName) {
    std::string key = "map." + mapStem(mapFile) + ".player." + std::to_string(index + 1);
    if (dataName.size() > 1 && dataName[0] == '@') return loc.text(dataName);
    return loc.trOr(key, dataName);
}

} // namespace aiverse::game
