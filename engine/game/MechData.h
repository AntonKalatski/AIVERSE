// Included by GameData.h after Stat / StatMod / layers.
// Data of the mechanics added for the "top-100 strategy games" plan (agent-mech): stances, retreat,
// transports and garrisoned infantry, ... Parsed in MechData.cpp from optional JSON blocks; a game
// that uses none of them loads, plays and hashes exactly as before.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../engine/core/Fixed.h"

namespace aiverse::game {

enum class StanceMode : uint8_t { Aggressive = 0, Defensive = 1, Hold = 2, Passive = 3 };

// "transport": units (or a structure) carrying other units: dropships, APCs, bunkers, town centres.
struct TransportDef {
    int slots = 0;                         // >0: is a transport; passengers take `cargoSize` slots each
    uint64_t acceptTags = 0;               // 0: any tag
    uint8_t acceptLayers = 1;              // move layers it takes (ground by default)
    int fireFrom = 0;                      // passengers that shoot from inside (bunker); 0 = none
    Real loadRange = Real::fromRatio(3, 2);   // contact distance to board
    Real unloadInterval = Real::fromRatio(1, 2); // seconds between two passengers leaving
    Real killOnDeath = Real::fromInt(1); // share of passengers dying with it (default: all for units, none for structures)
    bool killOnDeathSet = false;
    Real heal{};                          // hp per second healed inside
    Real damagePerCargo{};                // its own weapons: +x damage multiplier per passenger (arrows)
    bool weaponFromCargo = false;          // shoots with the first passenger's weapons (IFV)
};

// "toggle" on an ability: casting switches a status on and off (cloak, burrow, siege mode), draining energy.
struct ToggleDef { int ability = -1; int16_t status = -1; Real drain{}; };

struct VeterancyTable {
    std::vector<Real> xp;                 // xp needed for rank 2, 3, ...
    std::vector<StatMod> perLevel;         // per rank above 1
    bool set = false;
};

struct ItemDef {
    std::string id, name;
    std::vector<Amount> cost;
    std::vector<StatMod> mods;             // while carried
    Real heal{}, energy{};                // on use
    int16_t status = -1;                   // on use: status on the user
    Real statusDuration = Real::fromInt(10);
    int charges = 0;                       // uses (0: passive only)
    bool consumable = true;                // used up at 0 charges
};
struct ItemDrop { uint16_t item = 0; Real chance = Real::fromInt(1); };

// A repeating cycle (day/night, seasons): each phase applies a player status to every player.
struct CyclePhase { std::string id; Real until{}; int16_t status = -1; };
struct CycleDef { std::string id; Real length = Real::fromInt(600); Real offset{}; std::vector<CyclePhase> phases; };
// Hazard: objects on a resource field (tiberium) or in a map area get a status / take damage.
struct HazardDef { int16_t field = -1; std::string area; int16_t status = -1; Real damage{}; uint64_t tags = 0; uint8_t layers = 1; };

struct MechType {
    StanceMode stance = StanceMode::Aggressive;
    bool stanceSet = false;
    bool retreatPoint = false;             // retreating units run to the nearest own one
    int cargoSize = 1;                     // slots a passenger takes
    TransportDef transport;
    Real detects{};                       // >0: reveals invisible enemies within this radius (detector)
    std::vector<ToggleDef> toggles;
    int veterancy = -1;                    // -1: rules table, 0: none, 1: own table below
    VeterancyTable vetTable;
    Real killXp{};                        // xp its killer gets: explicit "xp", else its cost x veterancy.fromCost
    // stage 2
    bool wall = false;                     // built in lines (kCmdBuildLine)
    uint8_t gate = 0;                      // 1: lets its owner through, 2: owner and allies
    bool bridge = false;                   // over water: its footprint is walkable ground while it stands
    int16_t tunnel = -1;                   // tunnel network id (nydus): its transport cargo is shared by the network
    std::vector<int> ammo;                 // per weapon: shots before rearming (0 = unlimited)
    int dockSlots = 0;                     // airfield / helipad: aircraft rearm here
    Real rearmTime = Real::fromInt(1);   // dock: seconds per shot restored
    uint16_t mergeWith = 0xFFFF, mergeResult = 0xFFFF;   // archon: two of `mergeWith` (or this + it) -> result
    uint16_t splitType = 0xFFFF; int splitCount = 0;      // splits into N units
    bool market = false;                   // trades resources / is a trade destination
    Real tradeRate{};                     // trader: currency per cell of distance between markets per trip
    int inventorySlots = 0;
    std::vector<uint16_t> shopItems;       // shop: sells these items to heroes within shopRadius
    Real shopRadius = Real::fromInt(4);
    std::vector<ItemDrop> drops;           // creeps: items left on death
    // stage 3
    uint8_t givesCover = 0;                // structure: cover level for units next to it
    bool arcs = false; Real arcSide = Real::fromInt(1), arcRear = Real::fromInt(1);   // directional armor (damage multipliers)
    std::vector<Real> suppress, turretRate, crater;   // per weapon
    std::vector<uint16_t> infect;          // per weapon: kills rise as this type (0xFFFF none)
    uint16_t ruins = 0xFFFF;               // leaves this type when destroyed
    Real crushDamage{}; uint64_t crushTags = 0;
    int staff = 0;                         // workers inside (transport) needed to run at full speed
    uint16_t growUnit = 0xFFFF; Real growInterval{}; std::vector<Amount> growCost;   // population growth
    bool autonomous = false;               // acts on its own (Majesty heroes): bounties, enemies, exploring
    Real powerField{};                    // pylon: powers own structures within this radius
    bool needsPower = false;               // works and can be built only in a power field
    uint16_t infectSpawn = 0xFFFF; int infectCount = 0;   // structure overrun by an infecting attacker spawns these
    // stage 4
    Real moraleMax{};                     // 0: rules morale.max
    Real chargeBonus{}, chargeRun{}, chargeShock{}, chargeCooldown{};   // charge: run-up (cells), first-hit damage multiplier
    Real supplyRadius{};                  // depot: supplies own units within this radius
    // logistics: belts, producers, crafters, belt inputs
    Real beltSpeed{};                     // conveyor piece: cells per second
    uint64_t beltAccepts = 0;              // resources taken from belts into the owner's stock (bit per resource)
    int16_t outRes = -1; Real outAmount{}, outInterval{};   // producer: puts packets on adjacent belts
    std::vector<Amount> craftIn, craftOut; Real craftTime{};  // crafter: inputs from belts -> outputs to belts
    // free 3D flight: altitude band, climb rate, start altitude; ranges are measured in 3D
    Real altMin{}, altMax{}, altClimb{}, altStart{};
};

struct MechRules {
    bool any = false;                      // any agent-mech block present: the mech system runs
    // stances
    Real defendRadius = Real::fromInt(6);    // defensive stance: chase at most this far from home
    // retreat
    bool retreat = false;
    Real retreatSpeed = Real::fromRatio(5, 4);
    Real retreatDamageTaken = Real::fromRatio(3, 4);
    bool transports = false;
    bool detection = false;                // any type detects
    Real maxDetect{};
    bool toggles = false;
    bool veterancy = false;
    VeterancyTable vet;                    // rules "veterancy"
    bool vetHeal = true;                   // rank up heals fully
    Real vetFromCost = Real::fromInt(1); // xp for a kill without "xp": victim cost x this
    // stage 2
    bool walls = false, gates = false, bridges = false, tunnels = false, ammo = false, merge = false;
    std::vector<std::string> tunnelNets;   // tunnel network names (MechType::tunnel indexes this)
    // market: buy / sell resources for `currency` at prices that move with every trade
    bool market = false;
    int16_t currency = -1;
    std::vector<Real> basePrice;          // per resource (0: not traded)
    Real marketFee = Real::fromRatio(3, 10), priceStep = Real::fromInt(3), lot = Real::fromInt(100);
    Real tributeFee = Real::fromRatio(3, 10);
    bool tribute = false;
    bool diplomacy = false;                // players may change alliances (kCmdDiplomacy)
    bool traders = false;
    std::vector<ItemDef> items;
    bool hasItems = false;
    std::vector<CycleDef> cycles;
    std::vector<HazardDef> hazards;
    // card deck: player abilities are cards; only the `hand` first cards of a player's deck can be cast
    bool deck = false;
    int hand = 4;
    Real deployNear{};                    // >0: point player abilities only within this distance of own structures
    bool deployOwnHalf = false;            // ... or on the own half of the map (left/right by start position)
    // stage 3
    std::vector<Real> coverLevels;        // damage multiplier per cover level (index 0 = none)
    uint64_t coverTags = 0;
    bool suppression = false;
    Real supDecay = Real::fromInt(10), supSuppressed = Real::fromInt(30), supPinned = Real::fromInt(80);
    Real supSpeed = Real::fromRatio(1, 2), supAttack = Real::fromRatio(3, 4);
    uint64_t supTags = 0;
    bool combat3 = false;                  // arcs / turrets / crew / infect / craters / crush present
    bool staffing = false, growth = false, autonomy = false, power = false, infection = false, ruinsAny = false;
    bool rounds = false;
    Real prepareTime = Real::fromInt(30), fightTime = Real::fromInt(60);
    int roundCount = 10;
    bool roundReset = true;
    int16_t livesRes = -1;
    Real damagePerUnit = Real::fromInt(1);
    std::vector<Amount> roundIncome;
    // stage 4: morale and rout, fatigue, charge, supply lines
    bool morale = false;
    Real moraleMax = Real::fromInt(100), moraleRegen = Real::fromInt(2), hitLoss = Real::fromInt(100);
    Real allyDeath = Real::fromInt(6), allyRadius = Real::fromInt(6), flankSide = Real::fromRatio(3, 2), flankRear = Real::fromInt(2);
    Real waverAt = Real::fromInt(40), routAt = Real::fromInt(20), rallyAt = Real::fromInt(60), routSpeed = Real::fromRatio(5, 4);
    Real waverAttack = Real::fromRatio(17, 20), generalRegen = Real::fromInt(6), generalRadius = Real::fromInt(10), generalDeath = Real::fromInt(30);
    uint64_t moraleTags = 0, generalTags = 0;
    bool fatigue = false;
    Real fatRun = Real::fromInt(2), fatFight = Real::fromInt(4), fatRecover = Real::fromInt(5);
    Real tiredAt = Real::fromInt(50), exhaustedAt = Real::fromInt(85), tiredMul = Real::fromRatio(17, 20), exhaustedMul = Real::fromRatio(3, 5);
    uint64_t fatigueTags = 0;
    bool charge = false;
    bool supply = false;
    uint64_t supplyTags = 0;
    Real supplyAttrition = Real::fromRatio(1, 100), supplySpeed = Real::fromRatio(4, 5), supplyAttack = Real::fromRatio(4, 5);
    bool battle() const { return morale || fatigue || charge || supply; }
    bool armyBlock = false;                // rules "flowFields": attack-move groups of more than 24 form a block of rows
    bool conveyors = false;
    // turn-based mode (TB): players act in turns on the same simulation
    bool altitude = false;   // some type flies in 3D (SP)
    bool turns = false;
    Real turnMoveSeconds = Real::fromInt(4);   // move budget per turn = type speed x this
    int turnAttacks = 1;                         // shots per weapon per turn
    Real turnTimeLimit{};                       // >0: the turn ends by itself after this many seconds   // BA: big armies share flow fields
    int findItem(const std::string& id) const { for (size_t i = 0; i < items.size(); ++i) if (items[i].id == id) return int(i); return -1; }
};

} // namespace aiverse::game
