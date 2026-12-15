// Strategic layer (agent-mech stage 5, TB): a turn-based campaign map of provinces and armies that launches unit
// battles on the same game data and takes their result back.
//
// ECS: a campaign is its own World (StrategicGame::world). Provinces, armies and factions (player seats) are
// entities with plain-data components (CampaignProvince, CampaignArmy, CampaignFaction); the campaign-wide data
// (rules, turn order, recruit costs, battle log, diplomacy) is the CampaignState resource. All logic is the free
// functions below. Deterministic like the simulation (Fixed math, seeded RNG, fixed iteration order: provinces by
// index, armies by creation sequence); the whole state is JSON (campaignToJson / campaignFromJson) so it can be
// saved, shown through MCP and hashed. Battles are either auto-resolved (Lanchester square law on hp x dps) or
// simulated: a battle map is built from the two armies and played by bots on GameCore; the survivors return.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/data/Json.h"
#include "engine/game/StrategicDiplomacy.h"

namespace aiverse::strategic {

struct Stack { std::string type; int count = 0; };

// components
struct CampaignProvince {
    int index = 0;                     // authored order (the campaign JSON and the order API use it)
    std::string id, name;
    std::vector<Entity> adj;           // neighbour provinces (symmetric), ascending index
    int owner = 0;                     // player slot, 0 neutral
    std::vector<std::pair<int, Real>> income;   // resource index -> per turn
    Json terrain;                      // optional battle terrain rows (map "terrain" block)
    Real x{}, y{};                     // position on the strategic map (presentation, AI distances)
};
struct CampaignArmy {
    uint64_t seq = 0;                  // creation order: armies are always visited in it
    int id = 0, owner = 0;
    Entity at = kNullEntity;           // the province it stands in
    int movesLeft = 0;
    std::vector<Stack> units;
};
struct CampaignFaction {
    int slot = 0;                      // player seat 1..n
    std::string name;
    std::vector<Real> treasury;        // per resource
};

struct BattleReport {
    int turn = 0, province = 0, attacker = 0, defender = 0, winner = 0;
    bool simulated = false;
    std::vector<Stack> attackerBefore, defenderBefore, attackerAfter, defenderAfter;
};

// resource: campaign-wide data
struct CampaignState {
    Json rules;                        // the unit rules.json used for battles
    std::optional<CampaignDiplomacy> diplomacy;
    std::vector<std::string> resources;
    std::vector<std::pair<std::string, std::vector<std::pair<int, Real>>>> recruitCost;   // type -> cost
    std::vector<BattleReport> battles; // the battle log (history records, not world objects)
    int movesPerTurn = 1, current = 1, turn = 1, nextArmy = 1, winner = 0, players = 0;
    uint64_t seed = 1, nextSeq = 1;
    // battles: "auto" (default) or "simulate"; simulate runs GameCore with bots for at most `battleSeconds`
    std::string battleMode = "auto";
    int battleSeconds = 240;
    int battleW = 48, battleH = 32;
};

struct StrategicGame { World world; };

// Read views (values built from the components; `adj` and `at` are province indices).
struct Province {
    std::string id, name;
    std::vector<int> adj;
    int owner = 0;
    std::vector<std::pair<int, Real>> income;
    Json terrain;
    Real x{}, y{};
};
struct Army {
    int id = 0, owner = 0, at = 0;
    int movesLeft = 0;
    std::vector<Stack> units;
    int total() const { int n = 0; for (auto& s : units) n += s.count; return n; }
};

// def: the campaign map (see docs/game-format.md "Strategic map"); rules: the unit rules.json used for battles.
StrategicGame campaignCreate(const Json& def, const Json& rules, uint64_t seed = 1);   // throws std::runtime_error
StrategicGame campaignFromJson(const Json& state, const Json& rules);                  // a saved campaignToJson()
Json campaignToJson(const StrategicGame& g);
uint64_t campaignChecksum(const StrategicGame& g);
CampaignState& campaignState(StrategicGame& g);
const CampaignState& campaignState(const StrategicGame& g);

// orders (false + err when not allowed)
bool campaignMove(StrategicGame& g, int player, int army, int to, std::string* err = nullptr);
bool campaignRecruit(StrategicGame& g, int player, int province, const std::string& type, int count, std::string* err = nullptr);
// ends `player`'s turn (must be the current one); the next player collects income
bool campaignEndTurn(StrategicGame& g, int player, std::string* err = nullptr);
void campaignBotTurn(StrategicGame& g, int player);   // a simple strategic AI plays `player`'s turn (orders, then ends it)
bool campaignDiplomaticOrder(StrategicGame& g, int player, const Json& order, std::string* err = nullptr);

int campaignFindProvince(const StrategicGame& g, const std::string& id);
int campaignCurrent(const StrategicGame& g);
int campaignTurn(const StrategicGame& g);
int campaignWinner(const StrategicGame& g);
std::vector<Province> campaignProvinces(const StrategicGame& g);
std::vector<Army> campaignArmies(const StrategicGame& g);
const std::vector<BattleReport>& campaignBattles(const StrategicGame& g);
Real campaignTreasury(const StrategicGame& g, int player, int res);
bool campaignMayEnterProvince(const StrategicGame& g, int player, int province);
bool campaignMayConquerProvince(const StrategicGame& g, int player, int province);
bool campaignCanBotPlay(const StrategicGame& g, int player);
Json campaignDiplomacyView(const StrategicGame& g);
// builds the unit map JSON of a battle (attacker = player 1 on the left, defender = player 2 on the right)
Json campaignBattleMap(const StrategicGame& g, const Army& attacker, const Army& defender, int province);

} // namespace aiverse::strategic
