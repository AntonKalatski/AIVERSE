// Shared data lookups and inventory-based raider queries, retained even
// without the optional match/extraction lifecycle.
#include "Systems.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;
bool Raid::isRaider(Simulation& sim, Entity e) const {
    const Unit* u = sim.world().tryGet<Unit>(e);
    if (!u) return false;
    const UnitType& t = m_->rules().types[u->type];
    if (!R_.raiderTypes.empty() || R_.raiderTags)
        return std::find(R_.raiderTypes.begin(), R_.raiderTypes.end(), u->type) != R_.raiderTypes.end() || (t.tags & R_.raiderTags);
    return t.mech.inventorySlots > 0;
}

std::vector<Entity> Raid::raidersOf(Simulation& sim, uint8_t player) const {
    std::vector<Entity> out;
    sim.world().each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (o.player == player && u.hp > Real{} && !(u.flags & kUnitOffMap) && isRaider(sim, e)) out.push_back(e);
    });
    return out;
}

int RaidRules::findLoot(const std::string& id) const {
    for (size_t i = 0; i < loot.size(); ++i) if (loot[i].id == id) return int(i);
    return -1;
}
int RaidRules::findObjective(const std::string& id) const {
    for (size_t i = 0; i < objectives.size(); ++i) if (objectives[i].id == id) return int(i);
    return -1;
}
int RaidRules::findPoint(const std::string& id) const {
    for (size_t i = 0; i < points.size(); ++i) if (points[i].id == id) return int(i);
    return -1;
}

} // namespace aiverse::game
