// Data model of the generic unit layer. A game is described entirely by JSON:
//   rules.json  - resources, damage tables, unit/structure types, techs, factions, game-wide rules
//   maps/*.json - terrain (types, cliff levels, ramps, resource fields, regions), players,
//                 placed objects, roads, waves, victory overrides
//
// A type is a bag of optional blocks; the blocks present decide what an object can do. This lets
// the same code run any game the data describes.
#pragma once
#include <array>
#include "ProjectileFlightData.h"
#include <cstdint>
#include <string>
#include <vector>
#include "../../engine/core/Fixed.h"
#include "../../engine/data/Json.h"
#include "ModesData.h"

namespace aiverse::game {

constexpr uint16_t kNoType = UINT16_MAX;
constexpr uint8_t kHostileNeutral = 255;   // owner of creeps/monsters: hostile to every player

// ------------------------------------------------------------------ stats / modifiers
enum class Stat : uint8_t {
    MaxHp, Armor, Damage, Range, Speed, Sight, GatherRate, AttackSpeed, ProductionSpeed,
    EnergyRegen,    // multiplier on energy regeneration
    Defense,        // multiplier on garrison defense (units lost per assaulting unit)
    GarrisonCap,    // added to / multiplies the garrison maximum
    CooldownRate,   // multiplier on how fast ability cooldowns run (2 = twice as fast)
    UpgradeCost,    // multiplier on upgrade cost and time
    Lifesteal,      // share of dealt damage healed (added)
    DamageTaken,    // multiplier on damage received
    Scale,          // presentation only (rage makes units bigger)
    Armor2,         // second armor class ("pierceArmor": melee / pierce armor)
    Count };
Stat parseStat(const std::string& s, bool* ok = nullptr);

// lerp (statuses): the final value moves toward 1 by the summed lerp of all statuses
// floor (statuses): the product of the holder's status multipliers on this stat stays >= floor
struct StatMod { Stat stat = Stat::Damage; Fixed add{}; Fixed mul = Fixed::fromInt(1); Fixed lerp{}; Fixed floor{}; uint16_t stackingGroup = 0; };

// What a modifier applies to: types with any of `tags`, or one `type`, or everything.
struct ModTarget { uint64_t tags = 0; uint16_t type = kNoType; bool all = false; };

// ------------------------------------------------------------------ resources
enum class ResourceKind : uint8_t {
    Stock,     // gathered/earned and spent (gold, wood, ore, spice)
    Flow,      // produced per second, spent per second, stored up to a cap (TA metal/energy)
    Capacity,  // provided vs consumed, never stored (power)
};

struct ResourceDef {
    std::string id, name;
    ResourceKind kind = ResourceKind::Stock;
    Fixed start{};
    Fixed storage{};          // base storage cap (Flow always capped; Stock only when `capped`)
    bool capped = false;      // Stock: limited by storage (Dune silos)
    bool field = false;       // gathered from map cells (ore, spice)
    Fixed fieldRegrow{};      // per cell per second, up to fieldCellMax
    Fixed fieldCellMax = Fixed::fromInt(100);
    // Capacity deficit (used > provided)
    Fixed deficitProductionMult = Fixed::fromRatio(1, 2);
    uint64_t deficitDisableTags = 0; // objects with any of these tags stop working
    bool global = false;      // with rules.storage == "buildings": stays a player-wide stock (coins), not a good
    int16_t convertTo = -1;   // credited as another resource when delivered (ore -> credits)
    Fixed regen{};            // per second for every player (mana, morale)
    Fixed convertRate = Fixed::fromInt(1);
    // fidelity mechanics (Originals.cpp): gains on match events and player stat mods per whole unit held
    Fixed gainKill{}, gainCapture{}, gainCaptured{}, gainUpgrade{}, gainLost{}, gainDefended{};
    Fixed min{};              // floor (negative regen = decay)
    std::string hudLabelFormat;  // optional presentation pattern for the resource bar
    std::vector<std::pair<uint64_t, StatMod>> perUnitMods; // tags (0 = all) -> mod * floor(stock) (morale suns)
};

// ------------------------------------------------------------------ combat
enum Layer : uint8_t { kLayerGround = 1, kLayerAir = 2, kLayerNaval = 4, kLayerSandOnly = 8,
                      kLayerOrbit = 16 /* planets: orbit shell; units also carry kLayerAir (free movement, see over) */ };
// Can a weapon with these target layers hit a unit of `layer`? Orbit units only by weapons listing "orbit".
inline bool layerHit(uint8_t targets, uint8_t layer) { return (layer & kLayerOrbit) ? (targets & kLayerOrbit) != 0 : (targets & layer) != 0; }

// Armor model (rules "armor" / alias "armorModel"): one damage pipeline for every game (Originals.cpp mitigate).
enum class ArmorModel : uint8_t { Subtract = 0, Percent = 1, Classes = 2 };
constexpr uint16_t kDamagePure = 0xFFFF;   // damage type: no damage table; in the classes model armor is already applied
struct ClassAttack { uint16_t cls = 0; Fixed amount{}; };

// Shared target-tag policy: require at least one included tag, reject any excluded tag.
inline bool targetTagsMatch(uint64_t actual, uint64_t include, uint64_t exclude) {
    return (!include || (actual & include)) && !(actual & exclude);
}

struct WeaponDef {
    ProjectileFlight flight;
    std::string id;
    Fixed range = Fixed::fromInt(1);
    Fixed minRange{};
    Fixed damage = Fixed::fromInt(5);
    Fixed cooldown = Fixed::fromInt(1);
    bool preciseCooldown = true; // positive periods carry their remainder by default
    Fixed windup{}, backswing{}; // attack-speed-scaled seconds before release and after release
    bool hasAttackTiming() const { return windup.raw > 0 || backswing.raw > 0; }
    uint8_t targets = kLayerGround;
    uint64_t targetTags = 0, ignoreTags = 0;
    uint8_t extraTargets = 0; // distinct secondary targets for one accepted attack
    uint64_t extraTargetTags = 0, extraIgnoreTags = 0;
    Fixed projectileSpeed{};
    Fixed splash{};
    uint16_t damageType = 0;
    int16_t onHit = -1;                 // payload applied to the target on hit (poison, frost)
    Fixed onHitChance = Fixed::fromInt(1);
    Fixed chargeTime{};                 // >0: the weapon has to stay on one target this long before each shot
    Fixed rangeAspect = Fixed::fromInt(1); // elliptical range: z radius = range x this (isometric maps)
    uint8_t armorClass = 0;             // 0: armor, 1: armor2 (pierce)
    bool attackLight = true;            // "attackLight": false: the view adds no flash light when it fires (the game draws its own)
    bool hitsWalls = false;             // "hitsWalls": its projectiles stop at the walls of unit types ("walls")
    std::string wrecksTag;              // "wrecks": a direct hit destroys targets with this tag outright
    std::vector<std::pair<uint64_t, Fixed>> bonus; // extra damage vs targets with any of these tags
    Fixed killsCrew{};                  // chance per hit to kill the crew of a crewed target (Z snipers)
    std::vector<ClassAttack> attacks;   // classes model: class attacks (e.g. melee 6, cavalry +15)
};

inline bool weaponTargetMatches(const WeaponDef& weapon, uint8_t layer, uint64_t tags) {
    return layerHit(weapon.targets, layer) && targetTagsMatch(tags, weapon.targetTags, weapon.ignoreTags);
}

// ------------------------------------------------------------------ abilities and effects
struct Amount { uint16_t res = 0; Fixed value{}; };
} // namespace aiverse::game
#include "AbilityData.h"
#include "GridFieldData.h"
#include "RaidData.h"
#include <memory>
#include "RoutesData.h"
namespace aiverse::game {
// ------------------------------------------------------------------ economy blocks
struct GatherDef { uint16_t res = 0; Fixed carry = Fixed::fromInt(10); Fixed time = Fixed::fromInt(2); };

enum class BuildMode : uint8_t {
    Walk,   // builder stays and builds (several builders add up)
    Warp,   // builder starts the structure and leaves (Protoss)
    Morph,  // builder becomes the structure (Zerg)
};

enum class TerrainReq : uint8_t { Any, Rock, Creep };

struct Requirement { bool tech = false; uint16_t index = 0; };

// ------------------------------------------------------------------ dungeon / territory blocks
// Creature needs: hunger/sleep are satisfied in rooms, wages are paid from a stock.
struct NeedDef {
    bool enabled = false;
    Fixed interval = Fixed::fromInt(60);   // seconds until the need becomes active
    int16_t room = -1;                     // room type that satisfies it
    uint16_t structure = kNoType;          // ...or an own structure of this type (inn)
    Fixed starve{};                        // hp lost per second while the need is active
    Fixed time = Fixed::fromInt(4);        // seconds spent in the room
    std::vector<Amount> cost;              // paid when satisfied (food)
};
struct NeedsDef {
    NeedDef hunger, sleep;
    Fixed payInterval{};                   // >0: payday every N seconds
    std::vector<Amount> pay;
    std::vector<uint16_t> works;           // room types the creature works in when idle
    Fixed workTime = Fixed::fromInt(10);
    Fixed happyStart = Fixed::fromInt(1);
    Fixed unmetRate = Fixed::fromRatio(1, 100);    // happiness lost per second per unmet need
    Fixed recovery = Fixed::fromRatio(1, 200);     // gained per second when content
    Fixed slapLoss = Fixed::fromRatio(1, 10);
    Fixed unpaidLoss = Fixed::fromRatio(3, 10);
    Fixed leaveBelow = Fixed::fromRatio(1, 5);
    Fixed leaveAfter = Fixed::fromInt(30);
};
// Portal recruitment requirements: rooms of a minimum size and resources in stock.
// Production chain step: inputs from the building's inventory,
// outputs into it; raw producers have no inputs and may deplete a resource node/field nearby.
struct RecipeDef {
    bool enabled = false;
    std::vector<Amount> in, out;
    Fixed time = Fixed::fromInt(8);
    int16_t fromRes = -1;                  // depletes nodes / field cells of this resource within radius
    Fixed radius = Fixed::fromInt(8);
    int buffer = 2;                        // inputs kept / outputs held, in cycles
};
struct AttractDef {
    std::vector<std::pair<uint16_t, int>> rooms;   // room type, min cells (player total)
    std::vector<Amount> resources;                 // min stock
    Fixed weight = Fixed::fromInt(1);
};

}   // namespace aiverse::game
#include "MechData.h"   // agent-mech data (needs StatMod, Amount, layers)
namespace aiverse::game {

// ------------------------------------------------------------------ type
struct UnitType {
    MechType mech;                             // agent-mech blocks (MechData.h)
    std::string id, name;
    uint64_t tags = 0;
    bool structure = false;
    std::vector<std::array<Fixed, 4>> walls;   // "walls": [x, z, w, d] boxes (cells, centre offset and size) that stop hitsWalls shots
    bool collider = false;          // "collider": map entities of this type are static circles, not units (Colliders.h)
    // health
    Fixed maxHp = Fixed::fromInt(100);
    Fixed armor{};
    uint16_t armorType = 0;
    Fixed regen{};
    bool invulnerable = false;
    bool selectable = true;                    // player selection and pointer picking
    // body / movement
    Fixed radius = Fixed::fromRatio(1, 2);     // body radius: collisions, pathing clearance, edge-to-edge ranges
    Fixed visionBlock{};                       // "vision": {"blocks": h} — sight blocker of that height over its cells (trees, walls)
    Fixed eyeHeight{};                         // "vision": {"eye": h} — extra eye height (watch towers see further over obstacles)
    bool seesOver = false;                     // "vision": {"seesOver": true} — ignores obstacles (air units always do)
    Fixed mass = Fixed::fromInt(1);            // push resistance (default 4 * radius^2)
    uint8_t layer = kLayerGround;
    uint8_t pathLayer = kLayerGround;          // layer | slope class << 4: what pathing / passability get
    Fixed maxSlope = Fixed::fromInt(-1);       // move.maxSlope (heightfield terrain); <0: the layer's default
    Fixed speed{};
    Fixed transitSpeed{};                      // move.transitSpeed: interplanetary transfer speed (orbit units; 0 = 10 x speed)
    int footprintW = 0, footprintH = 0;
    Fixed sight = Fixed::fromInt(8);
    std::vector<WeaponDef> weapons;
    // energy & abilities
    Fixed maxEnergy{}, energyRegen{}, startEnergy{};
    std::vector<AbilityDef> abilities;
    std::vector<int16_t> statuses;             // permanent statuses (passives) every object of this type has
    int level = 1;                             // structure level (filters, level effects)
    bool blocksLanes = false;                  // lane walkers can't pass it while it stands (barrier)
    // hero
    bool hero = false;
    std::vector<int> xpLevels;                 // xp needed for level 2, 3, ...
    std::vector<StatMod> perLevel;             // added per level above 1
    Fixed xpValue{};                           // xp granted to enemy heroes when killed
    std::vector<Amount> bounty;                // resources granted to the killer
    bool unique = false;                       // at most one per player (heroes)
    // squad: hp pool split over members, damage scales with members alive
    int members = 1;
    std::vector<Amount> reinforceCost;
    Fixed reinforceTime = Fixed::fromInt(4);
    // economy
    std::vector<Amount> cost;
    Fixed buildTime = Fixed::fromInt(10);
    Fixed supplyUsed{}, supplyProvided{};
    std::vector<Amount> income;                // per second (Flow / Stock), can be negative
    std::vector<Amount> storage;               // raises caps
    std::vector<Amount> provides, consumes;    // Capacity resources (power)
    std::vector<uint16_t> produces;            // trains types (structures here = sidebar build)
    std::vector<uint16_t> researches;          // techs
    std::vector<uint16_t> builds;              // constructs these structures
    BuildMode buildMode = BuildMode::Walk;
    Fixed buildPower = Fixed::fromInt(1);
    std::vector<GatherDef> gathers;
    int16_t resourceNode = -1;
    Fixed resourceAmount{};                    // <0 = infinite
    bool ownerOnly = false;                    // only the owner gathers (farms, refineries)
    uint32_t dropoffMask = 0;
    std::vector<Requirement> requires_;
    // larva-style parallel production
    int chargesMax = 0;
    Fixed chargeInterval{};
    int16_t warpField = -1;      // warpIn.field: trains with kCmdAtPoint appear at a point inside an own field of this id
    Fixed warpTime{};            // warpIn.time: seconds the warping unit stays under construction
    // placement
    uint16_t placeOn = kNoType;                // must be built on top of this type (geyser, metal spot)
    bool takesOverNode = false;                // inherits the node's resource (refinery)
    TerrainReq terrainReq = TerrainReq::Any;
    bool extendsBase = true;                   // counts for build radius
    int creepRadius = 0;                       // spreads creep
    Fixed fieldSpawnRate{};                    // grows a resource field around it (ore mine)
    int16_t fieldSpawnRes = -1;
    int fieldSpawnRadius = 3;
    uint16_t deploysTo = kNoType;              // unit -> structure (MCV)
    std::vector<Amount> wreck;                 // leaves a reclaimable wreck
    bool sellable = true;
    // garrison
    int garrisonMax = 0;
    uint16_t spawnUnit = kNoType;
    Fixed spawnInterval{};
    bool capturable = false;
    Fixed garrisonDefense = Fixed::fromInt(1);
    Fixed garrisonDecay = Fixed::fromInt(1);
    bool entersGarrison = false;
    // control point
    Fixed captureTime{};                       // >0: captured by standing next to it
    Fixed captureRadius = Fixed::fromInt(3);
    bool victoryPoint = false;
    bool capturesRegion = false;               // owning the point owns its region and the structures in it (Z flags)
    // neutral behaviour
    Fixed leash = Fixed::fromInt(10);          // creeps return home beyond this distance
    bool wanders = false;                      // roams around its home (sandworm)
    Fixed wanderRadius = Fixed::fromInt(20);
    // classification
    bool worker = false;
    bool countsForVictory = true;
    bool key = false;                          // losing all key units loses the game (commander)
    // lane battler: produced automatically and released together on the global wave clock
    uint16_t waveUnit = kNoType;
    int waveCount = 1;
    std::vector<uint16_t> upgrades;            // in-place upgrades (structure levels)
    Fixed score = Fixed::fromInt(1);           // points to the killer's team (score victory)
    // dungeon / territory
    Fixed digRate{};                           // >0: digs marked diggable cells (hardness per second)
    Fixed claimerTime{};                       // >0: walks to frontier cells and claims them (seconds per cell)
    Fixed claimRadius{}, claimRate{};          // area claim around the unit (cells per second)
    bool claimedByTerritory = false;           // neutral structure joins whoever owns the territory next to it (portal)
    bool hasNeeds = false;
    NeedsDef needs;
    bool attractable = false;
    AttractDef attract;
    Fixed portalInterval{};                    // >0: portal: recruits attracted creatures
    std::vector<uint16_t> portalPool;          // empty: every attractable type
    // settlers economy
    Fixed storeCapacity{};                     // >0: storehouse (general goods buffer)
    RecipeDef recipe;
    Fixed carrierCapacity{};                   // >0: carrier hauling goods between buildings
    uint16_t trainFrom = kNoType;              // training consumes an idle own unit of this type (recruit)
    uint16_t autoTrainUnit = kNoType;          // continuous production into the field
    Fixed autoTrainInterval = Fixed::fromInt(5);
    // ---- fidelity mechanics (Originals.cpp)
    Fixed armor2{};                            // second armor class (pierce)
    std::vector<Fixed> classArmors;            // classes model: armor per class (missing = 0)
    uint64_t classMask = 0;                    // classes it has (bonus classes apply only when present)
    Fixed shieldMax{}, shieldRegen{}, shieldDelay = Fixed::fromInt(10), shieldArmor{}; // regenerating shields
    int maxGatherers = 0;                      // resource node: workers harvesting at once (e.g. 5, or 1 for one at a time)
    int16_t fieldId = -1;                      // provides a power field (pylon) of this id
    Fixed fieldRadius{};
    int16_t needsField = -1;                   // structure works / may be placed only inside an own field
    int queueSlots = 1;                        // items produced in parallel (reactor)
    bool crewed = false;                       // vehicle / gun with a crew: killsCrew empties it (owner 0) until manned again
    uint16_t crew = kNoType;                   // ... manned by this unit type (Z drivers; informational)
    bool crewOpen = false;                     // "crew": {"accepts": tags} / true: units with these tags (any mobile unit
    uint64_t crewAccepts = 0;                  //   without tags) man it even without "crews"
    bool crews = false;                        // this unit can man empty crewed vehicles
    uint64_t infectBy = 0;                     // killed by a unit with any of these tags: becomes `infectSpawn`
    uint16_t infectSpawn = kNoType;
    int infectCount = 1;
    int eats = 0;                              // neutral: submerges after this many kills (sandworm)
    Fixed resurface = Fixed::fromInt(60);
    int16_t onDeath = -1;                      // payload applied where it dies (commander explosion)
    int upgradeGarrison = 0;                   // upgrading into this type costs garrison units
    uint16_t captureAs = kNoType;              // turns into this type when captured (loses a level)
    int garrisonKeep = 0;                      // units that always stay home when sending
    bool clash = false;                        // units in transit fight hostile units they meet
    std::vector<std::pair<ModTarget, StatMod>> playerMods; // every completed one modifies the owner's types
    int playerModsMax = 0;                     // count at most this many (0 = all)
    std::vector<std::vector<Fixed>> playerModsByCount;   // per playerMods entry: `byCount` mul for 1..N owned (empty = mul^n)
    std::vector<std::vector<int>> learnAt;     // per ability: hero levels for skill levels 1, 2, ...
    Fixed costGrowth{};                        // cost * (1 + growth * owned)
    uint64_t crushTags = 0;                    // moving over units with these tags kills them (crushing vehicles)
    uint32_t factionMask = 0;                  // "factions": only these factions may train / build it (0 = all)
    bool autoTrainAdvance = true;              // autoTrain.advance: false = the new units stay home
    int requiresRegions = 0;                   // trainable only with this many own regions (Z factory tech levels)
    bool ownsRegion = false;                   // its region (and the territory cells of it) follow its owner
    int16_t deathFieldRes = -1;                // dying spreads a resource field (Dune spice bloom)
    Fixed deathFieldRadius = Fixed::fromInt(3), deathFieldAmount = Fixed::fromInt(100);
    // ---- foundations and traps (Fidelity.cpp)
    bool foundation = false;                   // concrete slab: once placed its cells become the owner's foundation, the slab goes away
    bool weathers = true;                      // "weathers": false - never damaged by a missing foundation (walls, turrets)
    int16_t trap = -1;                         // index into Rules::traps
    std::vector<FieldEmitDef> fieldEmit;       // "field": grid field emitters (GridFieldData.h)
    Json view;
    Json cardSlot;
    std::string hotkey;  // client command-card shortcut
};

// ------------------------------------------------------------------ techs / factions / rules
struct TechDef {
    std::string id, name;
    std::vector<Amount> cost;
    int levels = 1;                            // repeatable: each level re-applies the effects
    Fixed costGrowth{};                        // cost * (1 + growth * levels already researched)
    Fixed time = Fixed::fromInt(30);
    std::vector<Requirement> requires_;
    std::vector<std::pair<ModTarget, StatMod>> effects;
    int requiresAnyCount = 0;                  // "requiresAny": {"count": 2, "of": [...]}: that many different types of the list (ages)
    std::vector<uint16_t> requiresAny;
    Json cardSlot;
    std::string hotkey;  // client command-card shortcut
};

struct FactionStart { uint16_t type = 0; Fixed dx{}, dz{}; int count = 1; };
struct FactionDef { std::string id, name; std::vector<FactionStart> start; };

struct UpkeepTier {
    Fixed supply{}; Fixed gatherMult = Fixed::fromInt(1);
    uint32_t resMask = 0xFFFFFFFFu;            // resources affected (e.g. one resource only)
    Fixed incomeMult = Fixed::fromInt(1);      // multiplier on per-second income (CoH manpower upkeep)
};

// Damage model (rules "armor", alias "armorModel"): subtract, percent or classes.
struct ArmorRules {
    ArmorModel model = ArmorModel::Subtract;
    bool negativeExp = false;                  // percent: negative armor amplifies by 2 - (1 - k)^-a (exact) instead of 1 + min(-a*k, 0.71)
    bool plainFloor = false;                   // no armor rules at all: the original floor raw / 5 (no clamp at minDamage)
    std::vector<std::string> classes;          // classes model: class names; the first `baseClasses` always apply
    int baseClasses = 0;
    Fixed perPoint = Fixed::fromRatio(6, 100); // percent: reduction = a*k / (1 + a*k); negative armor amplifies
    Fixed minDamage{};                         // subtract: at least this much
    Fixed minShare = Fixed::fromRatio(1, 5);   // subtract: at least this share of the raw damage
};

// Heroes (rules "heroes").
struct HeroRules {
    bool skills = false;                       // abilities are learned with skill points (one per level + one at start)
    int max = 0;                               // heroes per player (0 = no limit)
    bool freeFirst = false;                    // the first hero costs no resources
    std::vector<uint16_t> tiers;               // hero n needs a structure from tiers[n-1..]
    bool revive = false;                       // training a dead hero again revives it with its level
    Fixed reviveShare = Fixed::fromRatio(1, 2), revivePerLevel = Fixed::fromRatio(1, 10);
    Fixed reviveTimeShare = Fixed::fromInt(1);
    Fixed reviveMaxTime{};                     // 0: no cap (seconds)
    std::vector<Amount> reviveMaxCost;
};

enum class VictoryMode : uint8_t { NoStructures, NoUnits, NoEntities, KeyUnits, Tickets, Survive, Score, Territory };

struct VictoryRules {
    VictoryMode mode = VictoryMode::NoStructures;
    Fixed tickets = Fixed::fromInt(500);
    Fixed ticketDrain = Fixed::fromInt(1);     // per second per point of difference
    Fixed surviveSeconds = Fixed::fromInt(600);  // survive / score: match length
    bool keyLoses = true;                        // score: losing all key structures ends the match at once
    Fixed share = Fixed::fromRatio(9, 10);       // territory: share of claimable cells that wins
};

// Fog of war (rules "fogOfWar"; a map may override "mode"). Visual keys of the block (colour,
// style, softness, grid ...) belong to the view and are ignored here.
//   full (default): unexplored black, explored dim, enemies only in sight
//   explored: the whole map starts explored (terrain known), enemies still only in sight
//   none: no fog at all, everyone sees everything
enum class FogMode : uint8_t { Full, Explored, None };
struct FogRules {
    FogMode mode = FogMode::Full;
    bool shareAllies = true;                  // allies see what each other sees
    // 3D line of sight on any terrain model: ground heights (cliff levels or heightfield) and
    // dynamic blockers (types with vision.blocks, smoke areas, undug rock) hide what lies behind.
    // Heightfield maps with heights.blockVision use line of sight anyway.
    bool lineOfSight = false;
    Fixed rockHeight = Fixed::fromInt(2);     // undug diggable rock as a blocker (0 = transparent)
    int ellipse = 1;                          // sight discs squashed along z: dx^2 + (ellipse dz)^2 <= r^2 (isometric fog: 2)
};

struct HeightRules {
    bool blockVision = true;                  // lower ground can't see higher ground
    Fixed missUphill{};                       // chance (0..1) to miss a target standing higher
    Fixed rangePerLevel{};                    // attacker standing higher gets more range
    Fixed damagePerLevel{};                   // multiplier added per level of advantage
};

// Computer player knobs (rules "ai" block, agent-ai-terrain): -1 / unset = the bot's defaults (ComputerPlayer.h AIConfig).
struct AIRules {
    int workersPerBase = -1, firstAttackArmy = -1, armyGrowth = -1, maxAttackArmy = -1;
    int towers = -1, scouts = -1, invasionSize = -1, climbWeight = -1, exposureWeight = -1;
    int escalateSeconds = -1;
    int terrain = -1;                         // 0 / 1
};

// Per-slot computer player (map players[i].ai): a preset (ComputerPlayer.h applyAIPreset) plus the rules "ai" knobs and
// thinkTicks / aggression. Applied after rules "ai": defaults -> rules ai -> slot preset -> slot keys.
struct AIPlayerRules {
    bool set = false;
    std::string preset;                       // easy normal hard rush defender economist ("" = none)
    AIRules knobs;
    int thinkTicks = -1;                      // 1..3600
    int aggressionMilli = -1;                 // 100..4000 (1000 = 1.0)
};
// Parses rules "ai" knobs into `out` (errors name `where`.<key>); used by the rules block and map players[i].ai.
void parseAIKnobs(const class Json& a, AIRules& out, const std::string& where);
AIPlayerRules parseAIPlayerRules(const class Json& j, const std::string& where);
bool isAIPreset(const std::string& name);   // names accepted by applyAIPreset (ComputerPlayer.h)

// Terrain model (rules "terrain" block; visual keys there belong to the view and are ignored here).
//   levels (default): cliff levels + ramps, exactly the classic behaviour; flat: levels ignored (all 0);
//   heightfield: map corners drive surface height, slope passability, uphill speed, line of sight.
enum class TerrainModel : uint8_t { Levels, Flat, Heightfield };
struct TerrainRules {
    TerrainModel model = TerrainModel::Levels;
    Fixed maxSlopeGround = Fixed::fromInt(1);  // rise per cell a ground unit can climb (1 = 45 degrees)
    Fixed maxSlopeSand = Fixed::fromInt(-1);   // <0: same as ground
    Fixed buildSlope = Fixed::fromRatio(35, 100); // steepest cell a structure may stand on
    Fixed uphillSpeed = Fixed::fromRatio(1, 2);   // speed *= 1 - uphillSpeed * climb (climb = rise per cell along the move)
    Fixed downhillSpeed = Fixed::fromRatio(1, 5); // speed *= 1 + downhillSpeed * descent
    Fixed eyeHeight = Fixed::fromInt(1);       // line of sight starts this high above the ground
    Fixed targetHeight = Fixed::fromRatio(1, 2); // a cell counts as seen when this point above it is in sight
    std::vector<Fixed> slopeClasses;           // per-type move.maxSlope values (class 1..15; 0 = layer default)
    bool heightfield() const { return model == TerrainModel::Heightfield; }
};

struct RegionRules {
    bool enabled = false;
    std::vector<Amount> claimCost;
    Fixed claimCostGrowth{};                  // +x * owned regions
    bool buildOnlyOwned = true;
    Fixed productionPerRegion{};              // production speed bonus per owned region beyond the first (Z)
    bool requireExplored = false;             // a region must have been seen before it can be claimed
    bool supplyLines = false;                 // income of points counts only in sectors linked to an own key structure (CoH)
    bool clearFirst = false;                  // a region with hostile creatures in it can't be claimed
};

// Diggable terrain: map character -> hardness and what digging it yields (gold veins, gems).
struct DiggableDef { char ch = 'D'; Fixed hardness = Fixed::fromInt(3); std::vector<Amount> yields; bool infinite = false;
                     bool fortifiable = true; };   // workers may reinforce it into an owned wall (territory.fortify); default: plain rock only

// Painted rooms: effects scale with the number of cells the player owns of that room type.
struct RoomDef {
    std::string id, name;
    std::vector<Amount> cost;                  // per cell
    Fixed supply{};                            // per cell: creature capacity (lair)
    std::vector<Amount> income, storage, provides; // per cell
    std::vector<Amount> workYield;             // per working creature per second (library research)
    std::vector<Amount> workCost;              // per working creature per second (training)
    Fixed workXp{};                            // xp per second for working heroes/levelled creatures
    Json view;
};

enum class ClaimBy : uint8_t { Both, Units, Workers };
struct TerritoryRules {
    bool enabled = false;
    ClaimBy claimBy = ClaimBy::Both;
    bool startFromRegions = false;             // owned regions start as owned territory
    int startRadius = 0;                       // cells around starting structures / start points
    bool buildOnlyOwned = false;
    std::vector<Amount> incomePerCell;         // per owned cell per second (e.g. mana)
    Fixed fortifyTime{};                       // > 0: claimer workers reinforce diggable rock next to own floor into owned walls (seconds per cell)
};

struct HandRules {
    int max = 0;                               // 0: no hand
    bool ownTerritoryOnly = true;              // pick up / drop only on own territory (when territory is enabled)
    Fixed slapDamage = Fixed::fromInt(5);
    Fixed slapDuration = Fixed::fromInt(10);
    Fixed slapSpeed = Fixed::fromRatio(3, 2);  // speed / work multipliers while slapped
    Fixed slapWork = Fixed::fromRatio(3, 2);
};

struct PossessionRules { bool enabled = false; bool firstPerson = false; std::vector<Amount> cost, drain; };

struct RoadNetworkRules {
    bool enabled = false;
    std::vector<Amount> cost;                  // per road cell
    Fixed speed = Fixed::fromRatio(3, 2);      // movement multiplier on road cells
    bool required = true;                      // deliveries only between buildings on one road network
};

// Local avoidance between moving units.
// rules movement.flowField: shared flow fields instead of one path search per unit (FlowField.cpp)
struct FlowFieldRules {
    int minGroup = 0;                 // move / attack-move / patrol orders of >= this many units use a field (0 = never)
    int minCells = 0;                 // ... for units at least this many cells (Chebyshev) from the goal; nearer ones keep A*
    bool waves = false;               // scripted and lane waves march along fields
    Fixed spread = Fixed::fromRatio(4, 10);   // goal area radius = 0.3 + spread * sqrt(units) world units
    int maxFields = 64;
    int budgetMB = 32;
    bool enabled() const { return minGroup > 0 || waves; }
};
struct MovementRules { bool rvo = true; bool separation = true; int neighbors = 8; Fixed timeHorizon = Fixed::fromRatio(3, 2);
                       FlowFieldRules flow;
                       bool blockedGoalNearest = false;   // movement.blockedGoals: "nearest" (vs "search")
                       uint8_t pathMode = 0;              // movement.pathfinding: 0 "grid", 1 "navmesh", 2 "composite" (deprecated name "hybrid"; MapGrid::PathMode)
                       Fixed hybridMazeRatio = Fixed::fromRatio(15, 100);   // movement.hybrid.mazeRatio
                       bool airOverRock = true;           // false: fliers are confined to open cells (ground / water) - no flying over undug rock / '#'
                       int planetHpaCells = 256 * 256;    // planets: HPA* on bodies with >= this many cells (0 = all)
                       // movement.pathRequests "async": unit path searches go through the NAV path request scheduler
                       // (PathRequestQueue: priority with aging, pathBudget searches per tick); a unit waits (moving, no
                       // path) until its search runs. Default "sync": searches run when asked, bit for bit as before.
                       bool asyncPaths = false;
                       int pathBudget = 8;                // movement.pathBudget: searches per tick (async)
                       int pathAging = 30;                // movement.pathAging: +1 priority per this many waited ticks (0: none)
                       Fixed magicBox{}; };               // movement.magicBox: a group within this radius of its centre keeps its shape on a move; 0 = off

// Lanes: generated spline paths between garrison buildings.
struct LaneRules { bool enabled = false; int left = 0, right = 0; Fixed spacing = Fixed::fromRatio(35, 100); };

enum class CostModel : uint8_t { Upfront, Progressive };

// Concrete foundations: structures not standing on the owner's foundation cells start damaged and
// weather down to `floor` of their max hp (scaled by the share of bare cells).
struct FoundationRules {
    bool enabled = false;
    Fixed startHp = Fixed::fromRatio(1, 2);    // hp share of a fully bare structure when it is finished
    Fixed decay = Fixed::fromRatio(1, 4);      // share of max hp lost per minute when fully bare
    Fixed floor = Fixed::fromRatio(1, 2);      // weathering stops at this share (fully bare)
    bool lostWithBuilding = true;              // a destroyed structure takes the foundation under it
};

// Traps: a structure that fires a payload at enemies stepping near.
struct TrapDef {
    Fixed radius = Fixed::fromInt(1);          // trigger radius around the trap
    TargetFilter filter;                       // who sets it off (enemy units by default)
    int16_t payload = -1;                      // effects; target = the victim, point = its position
    int charges = 0;                           // 0: unlimited
    Fixed rearm = Fixed::fromInt(2);           // seconds before it can fire again
    Fixed armTime{};                           // seconds after completion before it works
    bool hidden = true;                        // invisible to enemies until it fires (detectors see it)
    Fixed revealFor = Fixed::fromInt(3);       // visible this long after firing
    bool removeWhenEmpty = true;               // destroyed when the last charge is used
};

struct ProgressionRules;   // ProgressionData.h
enum class AcquisitionOrder { Nearest, RowMajor };

struct Rules {
    AcquisitionOrder acquisitionOrder = AcquisitionOrder::Nearest;
    // One-based IDs for opt-in strongest-wins timed stat modifier groups.
    std::vector<std::string> modifierGroups;
    // Optional final movement speed bounds; absent keys preserve legacy behavior.
    bool hasMinUnitSpeed = false, hasMaxUnitSpeed = false;
    Fixed minUnitSpeed{}, maxUnitSpeed{};
    bool scriptedAI = false;                  // external ComputerPlayer must yield to the game's controller
    std::string aiController = "builtin";     // rules ai.controller: builtin, scripted or a registered kind (AIControllers.h)
    MechRules mech;                           // agent-mech rules (MechData.h)
    bool overkill = false;                    // targeting.overkill: auto-targeting skips enemies already doomed by shots in flight
    std::vector<ResourceDef> resources;
    std::vector<std::string> tagNames;
    std::vector<std::string> armorTypes, damageTypes;
    std::vector<std::vector<Fixed>> damageTable;
    std::vector<UnitType> types;
    std::vector<TechDef> techs;
    std::vector<FactionDef> factions;
    std::vector<UpkeepTier> upkeep;
    Fixed supplyCap = Fixed::fromInt(200);
    int maxQueue = 5;
    CostModel costModel = CostModel::Upfront;
    Fixed sellRefund = Fixed::fromRatio(1, 2);
    int buildRadius = 0;                      // >0: structures only near own structures
    Fixed levelHeight = Fixed::fromRatio(3, 2);
    Fixed waveClock{};                        // >0: wave spawners release units every N seconds
    std::vector<uint16_t> autoBuildPool;      // "BUILD" button: structures picked and placed automatically
    std::vector<Amount> autoBuildCost;        // cost of one auto build (empty: the type's own cost)
    Fixed autoBuildGrowth{};                  // cost grows by x per structure already auto-built
    VictoryRules victory;
    HeightRules heights;
    AIRules ai;
    FogRules fog;
    TerrainRules terrain;
    RegionRules regions;
    std::vector<DiggableDef> diggables;
    std::vector<RoomDef> rooms;
    TerritoryRules territory;
    HandRules hand;
    PossessionRules possession;
    std::vector<PlayerAbilityDef> playerAbilities;
    std::vector<std::vector<EffectDef>> payloads;   // every effect list (abilities, projectiles, areas, statuses...)
    std::vector<StatusDef> statuses;
    std::vector<std::string> statusTagNames;   // status tags (dispel), separate from type tags
    // built-in statuses used by effects that undo themselves (temporary capture, transform, links, illusions)
    int16_t stTemp = -1, stLink = -1, stRedirect = -1, stFake = -1;
    bool anyCollect = false;
    bool anyHitCap = false;
    bool anyDeathGain = false; // a status has `deathGain`    // a status has `hitCap` (dealDamage checks the target's statuses)   // a status has `collect` (sysGarrison scans for receivers)
    size_t userStatuses = 0;                   // statuses defined by the game (built-ins come after)
    int loadoutSlots = 0;                      // >0: players pick at most this many player abilities (map "loadout")
    int findStatus(const std::string& id) const;
    int findPlayerAbility(const std::string& id) const;
    bool buildingStorage = false;              // "storage": "buildings": goods live in building inventories
    RoadNetworkRules roadNetwork;
    LaneRules lanes;
    RouteRules routes;                         // lanes.routes / lanes.groups (RoutesData.h)
    MovementRules movement;
    bool settlers = false;                     // any settlers-economy mechanic present
    bool advancedEffects = false;              // statuses / delivery / skills beyond the original instant effects
    bool dungeon = false;                      // any dungeon / territory mechanic present (systems run)
    ArmorRules armor;
    HeroRules heroes;
    bool originals = false;                    // any fidelity mechanic (Originals.cpp) present: its system runs, its state is hashed
    std::vector<uint16_t> playerModTypes;      // types with playerMods (forges)
    std::vector<uint16_t> perUnitResources;    // resources with perUnit mods (morale)
    // foundations, traps, group teleports, charge effects (Fidelity.cpp)
    FoundationRules foundation;
    std::vector<TrapDef> traps;
    bool fidelity = false;                     // any of them present: their system runs, their state is hashed
    int16_t stTrapHidden = -1, stTrapSeen = -1; // built-in statuses of hidden / exposed traps
    std::vector<GridFieldDef> gridFields;      // rules "fields" (GridFieldData.h); maps add / override in setup
    RaidRules raid;                            // rules "raid" (RaidData.h): extraction raids
    std::shared_ptr<const ProgressionRules> progression;   // rules "progression" (ProgressionData.h); null without the block
    ModesRules modes;                          // match modes, timed rules, resource levels, match stats (ModesData.h)

    int findRoom(const std::string& id) const;
    int findDiggable(char c) const;
    int findType(const std::string& id) const;
    int findResource(const std::string& id) const;
    int findTech(const std::string& id) const;
    int findFaction(const std::string& id) const;
    uint64_t tagMask(const std::string& name) const; // 0 if unknown
    Fixed damageMult(uint16_t dmgType, uint16_t armorType) const;
    bool matches(const ModTarget& t, uint16_t type) const;
};

Rules loadRules(const Json& j);        // throws std::runtime_error with a readable message
void loadFlowFieldRules(const Json& j, FlowFieldRules& out, const std::string& where);   // movement.flowField (rules or map)
void loadMechRules(Rules& r, const Json& j);   // MechData.cpp, called by loadRules after types are parsed
// Unit designs (UD): rules "designs": {"chassis": {...}, "parts": {...}} and types with "design": {"chassis", "parts"}
// expand into plain type blocks. Returns a copy without "designs"; loadRules calls it when the block is present.
Json expandDesigns(const Json& j);
void loadMechStage4(Rules& r, const Json& j);   // MechData4.cpp: morale, fatigue, charge, supply, conveyors
VictoryRules loadVictory(const Json& j, const VictoryRules& def);
// match modes (ModesData.cpp): loadRules calls loadModes; setup merges rules / preset / map and parses the result
void loadModes(Rules& r, const Json& j);
ModesRules parseModes(const Rules& r, const Json& modes);
std::vector<TimedRule> parseTimedRules(const Rules& r, const std::string& where, const Json& list);
Json effectiveModes(const Json& rules, const Json& map, std::string* presetId);

} // namespace aiverse::game
