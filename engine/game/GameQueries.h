// Shared match queries for native systems and the game Lua bindings.
// All returned references are borrowed until structural changes or world replacement.
#pragma once
#include "GameState.h"
#include "Script.h"

namespace aiverse::game {
struct TriggerSet;
struct RulesConfig { std::shared_ptr<const Rules> rules; };
inline const Rules* gameRules(const World& w) {
    const RulesConfig* c = w.resourceConst<RulesConfig>();
    return c ? c->rules.get() : nullptr;
}
const TriggerSet& triggerSet(const World& world);
const ModesRules& modesRules(const World& world);

bool hostileSides(const World& world, uint8_t a, uint8_t b);
int mapLevel(const World& world, Vec3 point);
Real mapHeight(const World& world, Vec3 point);
bool meetsRequirements(const World& world, uint8_t slot, const std::vector<Requirement>& requirements);
bool canPayCost(const World& world, uint8_t slot, const std::vector<Amount>& cost, Real supply = {}, int* missing = nullptr);
bool abilityInHand(const World& world, uint8_t slot, int index);
bool abilitySilenced(const World& world, uint32_t tick, uint8_t slot, int index);
// Definition lookup requires a valid index in gameRules(world)->playerAbilities.
const PlayerAbilityDef& abilityDefinition(const World& world, uint8_t slot, int index);
bool abilityAvailable(const World& world, uint32_t tick, uint8_t slot, int index);
std::vector<int> connectingLanes(const World& world, Entity from, Entity to);
bool maySend(const World& world, Entity from, Entity to);
Real laneLength(const World& world, Entity from, Entity to);
bool matchScreen(const World& world, Vec3& center, Vec2& size);
bool withinScreen(const World& world, Vec3 point);
int territoryCellCount(const World& world, uint8_t player);
} // namespace aiverse::game
