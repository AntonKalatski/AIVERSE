// Generic computer player for the data-driven RTS module. Like a human it only reads the state
// and submits Commands, so it never desyncs and replays do not re-run it.
// It adapts to the data: economy-and-army play when the game has workers/producers,
// garrison "send" play (Mushroom Wars) when the player owns growing garrisons.
#pragma once
#include "AIControllers.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../core/Random.h"
#include "GameCore.h"

namespace aiverse::game {

struct AIConfig {
    uint32_t thinkTicks = 10;     // reaction time
    int workersPerBase = 14;
    int firstAttackArmy = 8;
    int armyGrowth = 4;           // each wave needs this many more units
    int maxAttackArmy = 16;       // ...up to this many (supply caps would otherwise stall the attacks)
    Fixed aggression = Fixed::fromInt(1);
    // agent-ai-terrain knobs (rules "ai" block overrides the fields it names, see docs/game-format.md)
    bool terrain = true;          // terrain analysis: high-ground rally / siege spots, routes, watch posts, chokepoint towers
    int climbWeight = 24;         // route cost per level climbed (x10 = one cell)
    int exposureWeight = 12;      // route cost per level of higher ground overlooking a cell
    int towers = 1;               // defensive structures at the chokepoint toward the enemy once raided (0 = none)
    int scouts = 1;               // units holding watch posts on high ground
    uint32_t escalateSeconds = 300; // no enemy structure destroyed for this long: escalate (bigger waves, siege, economy targets)
    int invasionSize = 6;         // planets: orbit units gathered before an invasion of another body
};
// Bot presets (map players[i].ai.preset, aiverselib bots-commander settings): changes only the fields the preset names.
// False for an unknown name (isAIPreset in GameData.h lists the same names).
bool applyAIPreset(AIConfig& c, const std::string& name);
struct AITerrain;

class ComputerPlayer {
public:
    ComputerPlayer(uint8_t player, uint64_t seed, AIConfig cfg = {}) : player_(player), rng_(seed, player), cfg_(cfg) {}
    void update(Simulation& sim);
    static constexpr bool builtinAvailable() {
#if defined(AIVERSE_GAME_NO_BUILTIN_COMPUTER_PLAYER)
        return false;
#else
        return true;
#endif
    }
    uint8_t player() const { return player_; }
    // Bot state for save states (next to Simulation::serialize): a bot restored from it plays on exactly like
    // the one that was saved; the terrain analysis is rebuilt from the map on the first think.
    std::string saveState() const;
    bool loadState(const std::string& bytes);

private:
    void updateBuiltin(Simulation& sim, GameCore& module);
    void economy(Simulation& sim, GameCore& m);
    void military(Simulation& sim, GameCore& m);
    void garrisonPlay(Simulation& sim, GameCore& m);
    void special(Simulation& sim, GameCore& m);   // deploy, sidebar placement, claims, auto-build, upgrades, research
    void dungeon(Simulation& sim, GameCore& m);   // mark digs toward objectives, paint rooms
    void settlers(Simulation& sim, GameCore& m);  // roads to buildings, production chains
    void mech(Simulation& sim, GameCore& m);      // agent-mech (MechAI.cpp): retreat the wounded, man bunkers, ...
    void mechEconomy(Simulation& sim, GameCore& m);   // market, trade carts, hero items, merges
    void originals(Simulation& sim, GameCore& m); // ComputerPlayerOriginals.cpp: hero skills, crews, garrison upgrades
    void fidelity(Simulation& sim, GameCore& m);  // ComputerPlayerFidelity.cpp: concrete slabs, traps
    // agent-ai-terrain (ComputerPlayerTactics.cpp): terrain-aware army control, build spots, stuck builders, planets
    void tactics(Simulation& sim, GameCore& m, std::vector<Entity>& idleArmy, std::vector<Entity>& army, bool defend);
    void applyRulesConfig(GameCore& m);
    void ensureTerrain(Simulation& sim, GameCore& m);
    bool findSpot(Simulation& sim, GameCore& m, uint16_t type, Vec3 near, int radius, Vec3& out, bool defensive);
    void watchBuilders(Simulation& sim, GameCore& m);
    bool buildTowers(Simulation& sim, GameCore& m);
    int pickUnit(Simulation& sim, GameCore& m, const std::vector<uint16_t>& opts);
    static Fixed structureDps(const Rules& R, const UnitType& u, const UnitType& s);
    int materialProducer(Simulation& sim, GameCore& m, const std::vector<int>& count, int mode);
    bool waitForArmyProducer(Simulation& sim, GameCore& m, const std::vector<int>& count, int workers);
    struct SiegeGoal { int kind = 0, index = -1; };   // 1: build structure type, 2: research tech
    SiegeGoal siegeGoal(Simulation& sim, GameCore& m, const std::vector<int>& count);
    bool planetOps(Simulation& sim, GameCore& m, std::vector<Entity>& idleArmy);
    void refreshBases(Simulation& sim, GameCore& m);
    bool expand(Simulation& sim, GameCore& m, const std::vector<int>& count);   // a dropoff at the next resource when the near ones are gone
    bool build(Simulation& sim, GameCore& m, uint16_t type, int depth = 0, const Vec3* at = nullptr);
    bool train(Simulation& sim, GameCore& m, uint16_t type); // from any idle producer
    void send(Simulation& sim, Command c);
    void stateIo(class aiverse::Archive& a);

    uint8_t player_;
    Random rng_;
    AIConfig cfg_;
    uint32_t next_ = 0;
    int wave_ = 0;
    uint32_t lastBuildTick_ = 0;
    uint32_t lastTechTick_ = 0;
    bool saveForWorkers_ = false;
    bool saveForSiege_ = false;   // recomputed by economy() every think before military() reads it (not saved)
    uint32_t lastDungeonTick_ = 0;
    uint32_t lastSkillTick_ = 0;
    int savingFor_ = -1;          // player skill the bot saves resources for
    uint32_t savingUntil_ = 0;
    uint32_t lastSettlersTick_ = 0;
    uint32_t lastMechTick_ = 0;
    bool mechTurnAI(Simulation& sim, GameCore& m);
    uint32_t turnActed_ = 0;   // turn-based mode: false when it is not our turn; ends our turns   // few workers left and one can be trained: don't spend on the army
    // ---- agent-ai-terrain
    bool configured_ = false;
    int retreatPct_ = 25, holdSec_ = 30, crowdFree_ = 5, crowdCost_ = 6;
    uint32_t rallyTick_ = 0, lastSiteTick_ = 0;
    uint32_t allInTick_ = 0, spotRetryTick_ = 0, expandTick_ = 0, rebalanceTick_ = 0;
    bool raided_ = false, enemyDefenceless_ = false, hadStructure_ = false;            // enemies came to our base at least once
    std::shared_ptr<const AITerrain> terr_;   // immutable once built (copies of the bot share it)
    std::vector<uint8_t> savedPass_;          // walkable mask from a loaded save state (rebuilds terr_ the same)
    Vec3 home_{}, enemyHome_{};
    bool hasHome_ = false, hasEnemy_ = false;
    int homeCell_ = -1, enemyCell_ = -1;
    std::vector<int> mainRoute_, altRoute_;   // terrain-aware routes home -> enemy (cells)
    uint32_t routeTick_ = 0;
    int routeEnemyCell_ = -1;
    Vec3 rally_{};
    bool hasRally_ = false;
    int chokeCell_ = -1;                      // narrowest route cell on our side
    int watchCell_ = -1;                      // high-ground post for a scout
    std::vector<Entity> wave_units_, scouts_;
    std::vector<Vec3> waypoints_;
    size_t wp_ = 0;
    uint32_t wpTick_ = 0, waveTick_ = 0, holdUntil_ = 0, waveMoveTick_ = 0;
    Vec3 waveCentre_{};
    int waveStart_ = 0, waveEnemyStructs_ = 0;
    Entity waveTarget_;
    int escalation_ = 0, failedWaves_ = 0;
    uint32_t lastKillTick_ = 0, lastEscalateTick_ = 0, scoutTick_ = 0;
    int enemyStructsSeen_ = -1;
    struct StuckBuild { uint64_t entity = 0; uint32_t since = 0; Vec3 point{}; Fixed progress{}; };
    std::vector<StuckBuild> buildWatch_;
    std::vector<std::pair<int, uint32_t>> badSpots_;   // (cell, until tick)
    std::vector<std::pair<int, uint32_t>> noSpot_;     // (structure type, until tick): found no spot (save state v3)
    void markNoSpot(Simulation& sim, uint16_t type);
    bool noSpot(Simulation& sim, uint16_t type) const;
    // planets
    std::vector<Entity> invaders_;
    int invadeBody_ = -1, invasions_ = 0;
    uint32_t invadeTick_ = 0;
    bool enemyOffBody_ = false;              // no enemy structure shares our body: invasion is the only way
    AIControllerHolder ctl_;                 // rules ai.controller of a registered kind plays the slot (save state v4)
    std::string ctlKind_;                    // its kind name (saved with the controller state)
};

} // namespace aiverse::game
