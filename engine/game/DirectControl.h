// Top-down direct control (twin-stick heroes): rules "topDown" (docs/game-format.md § directly controlled heroes).
//
// One hero per player is steered by a sticky move vector + optional aim direction instead of unit orders. Input reaches
// the simulation only as kCmdDirectControl commands whose payload is quantized integers (binary-turn angles, per-mille
// magnitude, re-quantized by the sim to the rules' sectors / steps), so lockstep, rollback and replays see exactly the
// same values on every peer. The input is sticky (sent on change only): a rollback client that predicts "no commands"
// for a remote player keeps that hero moving with its last input, which is the dead reckoning a shooter wants.
//
// State lives in the DirectControlStore world resource (copied by rollback snapshots, hashed, saved by Save.cpp), so games
// without the block keep their checksums and save layout. Heroes carry kUnitPossessed: unit orders, the computer
// player's army code and automatic target acquisition leave them alone; this file moves them (acceleration, wall
// sliding over the map grid, push-out from other units), turns them and picks their weapon target (aim snap cone,
// auto-fire policy). The ordinary weapon system then fires at that target (cooldowns, projectiles, damage).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../data/Json.h"
#include "../net/HeroInput.h"
#include "GameState.h"   // sideOf / allSides over the pilots (ECS-only E1.7)

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

class GameHost;

// ---- command payloads: the engine's hero wire format (engine/net/HeroInput.h). kCmdDirectControl = net::kCmdHeroInput
// carries direct_control::pack(Input) (binary-turn angles: 0 = +Z, 16384 = +X), kCmdDirectControlAbility = net::kCmdHeroAbility
// carries direct_control::abilityParam(Ability) (index, tap / press / release / cancel, optional stick direction).
namespace direct_control = ::aiverse::direct_control;

// ---- rules "topDown"
enum class RetargetMode : uint8_t { Nearest, Keep };

struct DirectControlRules {
    bool enabled = false;
    std::vector<uint16_t> heroTypes;      // "heroes": the first own unit of one of these types is the player's hero
    Real respawn{};                      // seconds; 0: a dead hero stays dead
    // move
    Real accel = Real::fromInt(40), decel = Real::fromInt(60);   // units / s^2; 0 = instant
    Real turnRate{};                     // turns / s (data: degrees / s); 0 = instant facing
    bool collideUnits = true;
    // input quantization (clients use the same values; the sim re-quantizes every command)
    int sectors = 0, magnitudeSteps = 0;
    int32_t deadzone = 50;                // per mille
    // manual aim
    Real snapCos{};                      // cos(snapCone): aim snaps to the nearest target inside the cone
    bool snapOn = true, aimFires = true;
    bool faceTarget = false;   // aim.faceTarget: without manual aim the hero faces its auto-fire target, not the way it walks
    Real aimRange{};                     // 0: weapon range
    // auto-fire
    bool autoFire = true, fireWhileMoving = false, lineOfFire = true, preferArmed = false;
    Real autoCos = Real::fromInt(-2);   // cos(cone / 2); < -1: all around
    Real autoRange{};                    // 0: weapon range
    RetargetMode retarget = RetargetMode::Nearest;
    Real retargetSeconds{};              // "interval": nearest-target re-evaluation period (0: every tick)
    uint32_t retargetTicks = 0;           // the same in ticks (setup)
    Real switchMargin{};
    std::vector<uint16_t> priority;       // types preferred over everything else in range (first = highest)
    Real movingSpeed = Real::fromRatio(1, 10);   // |velocity| above this counts as moving (fireWhileMoving)
    // free fire (aim.freeFire): aiming / fire held with no target fires the weapon along the aim; the shot flies the
    // weapon range and stops on the first hostile body or wall. Off: the hero only shoots at targets.
    bool freeFire = false;
    // abilities: "hold" abilities repeat while their button is held; windups (castTime) run in the sim
    std::vector<std::string> holdIds;     // "abilities.hold": ability ids (of any hero type)
    bool rootWhileCasting = false;        // "abilities.rootWhileCasting": no movement during a windup
    // squad ("squad"): own units of these types follow the hero in a ring
    struct Squad {
        bool enabled = false;
        std::vector<uint16_t> types;
        int size = 0;                     // members per hero (0: every own unit of the types)
        Real radius = Real::fromInt(2); // ring radius around the hero
        Real tolerance = Real::fromRatio(1, 2);   // closer than this to its slot: a member stops
        bool rotate = true;               // the ring turns with the hero's facing
        bool fireWhileMoving = false;     // members hold fire while the hero moves
        uint32_t repathTicks = 5;         // "repath" seconds -> ticks: slot refresh period per member
        Real repathSeconds = Real::fromRatio(1, 4);
    } squad;
    // escape ("escape"): the player picks a point within speed * duration (client preview);
    // the sim validates it and moves the hero and its squad there, then the ability cools down
    struct Escape {
        bool enabled = false;
        Real duration = Real::fromInt(5);   // seconds of preview movement (the budget = hero speed * duration)
        Real cooldown = Real::fromInt(30);
        bool pause = true;                // client: a single-player match pauses while the point is chosen
    } escape;
    bool botProgression = false;          // "bot": {"progression": true}: skirmish bots walk to xp orbs / summon circles
                                          // first (raid bots always do)
    // computer pilot tuning ("bot", docs/direct-control.md § Bots); the defaults are the original fixed values
    struct BotPickup { uint16_t type = 0xFFFF; int64_t hurtBelowMilli = 1000; Real range = Real::fromInt(20); };
    struct Bot {
        Real orbRange = Real::fromInt(14);   // "orbRange": xp orbs this close are collected first ("weapon": the hero's weapon range)
        bool orbWeapon = false;
        int64_t swarmHealthMilli = 600;        // "kite.swarmHealth": below this health share a crowd is a threat too
        int swarmCount = 6;                    // "kite.swarmCount": armed foes in reach that make a crowd
        int64_t hitShareMilli = 50;            // "kite.hitShare": one hit of this share of max health is a threat at any health
        Real margin = Real::fromRatio(5, 2); // "kite.margin": a foe inside its weapon range + margin is about to reach the hero
        std::vector<BotPickup> pickups;        // "pickups": units (any owner) to walk over when hurt (heal / magnet pickups)
        bool pathCheck = false;                // "pathCheck": walk straight only when the body fits, skip unreachable goals
    } bot;
    bool extended = false;                // any of the blocks above: extra pilot state is hashed / saved
};

struct DirectControlPilot {
    Entity hero = kNullEntity;
    uint16_t heroType = UINT16_MAX;
    Vec3 home{};                          // respawn point (where the hero started)
    uint32_t respawnAt = 0;               // tick of a pending respawn (0: none)
    direct_control::Input input;                 // sticky, already re-quantized
    uint32_t inputTick = 0;
    bool controlHeld = false;             // a script / native module moves the hero now (getting into a car): the stick is ignored
    Vec3 vel{};
    Entity target = kNullEntity;
    uint32_t retargetAt = 0;
    // extended state (rules.extended only: hashed and saved then)
    int8_t held = -1;                     // ability whose button is held (press .. release)
    int32_t heldAngle = 0;                // the button's stick direction (binary turns), heldDir: present
    bool heldDir = false;
    int8_t casting = -1;                  // ability in its windup
    uint32_t castAt = 0;                  // tick the windup ends
    Entity castTarget = kNullEntity;
    Vec3 castPoint{};
    uint32_t escapeReadyAt = 0;           // escape cooldown (per player: survives hero replacement)
    std::vector<Entity> squad;            // followers in slot order (alive ones first)
};

// Ability button event in sim terms (kCmdDirectControlAbility after decoding / clamping)
struct DirectControlCast { int index = -1; Entity target = kNullEntity; Vec3 point{}; bool havePoint = false; bool haveDir = false; int32_t angle = 0; int32_t distance = 0; };

struct DirectControlStore {
    uint8_t active = 1;   // pilots: DirectControlPilot components on the seat entities (ECS-only E1.7), sideOf / allSides
};

class DirectControl {
public:
    bool active() const { return rules_.enabled; }
    const DirectControlRules& rules() const { return rules_; }
    // parses rules "topDown" (throws readable errors), adopts the heroes placed by the map / faction start
    void setup(Simulation& sim, GameHost& m, const Json& rulesJson);
    bool command(Simulation& sim, const Command& cmd);   // true: kCmdDirectControl / kCmdDirectControlAbility handled
    void tick(Simulation& sim);                          // movement + targeting (inside the movement system)
    void hash(Simulation& sim, Hasher& h) const;
    void io(Simulation& sim, Archive& a);
    DirectControlStore* store(Simulation& sim) const;
    Entity heroOf(Simulation& sim, uint8_t player) const;
    bool isHero(Simulation& sim, Entity e) const;
    bool heroVelocity(Simulation& sim, Entity e, Vec3& vel) const;   // local avoidance: heroes are moving obstacles
    // Computer player: the steering command a bot of `player` would send now (false: nothing to change)
    bool botCommand(Simulation& sim, uint8_t player, Command& out);
    // Computer pilot toward a goal (raid bot, any AI that would give the hero a move order): walk the path to `goal`
    // until within `stand` (then stop, so channels / interactions work), and give ground to armed foes that come
    // closer than `kite` (0: 35% of the weapon range) on the way. false: the input would not change.
    bool steerCommand(Simulation& sim, uint8_t player, Vec3 goal, Real stand, Command& out, Real kite = Real{});
    // Bot helpers ("bot" block): how far the hero collects xp orbs; the nearest reachable pickup to walk over now
    // (hurt below its threshold); whether the hero can walk to a point (always true without "pathCheck").
    Real botOrbRange(Simulation& sim, uint8_t player) const;
    bool botPickupGoal(Simulation& sim, uint8_t player, Vec3& goal, Real& stand) const;
    bool reachable(Simulation& sim, Entity hero, Vec3 to) const;
    // squad followers of a player's hero (alive, slot order); isFollower: a squad member of anyone
    std::vector<Entity> squadOf(Simulation& sim, uint8_t player) const;
    bool isFollower(Simulation& sim, Entity e) const;
    // escape: the furthest a player may go now (0: not available) and whether `to` is a valid destination
    Real escapeBudget(Simulation& sim, uint8_t player) const;
    bool escapeAllowed(Simulation& sim, uint8_t player, Vec3 to, std::string* why = nullptr) const;
    uint32_t escapeReadyAt(Simulation& sim, uint8_t player) const;
    // ring slot of member i of n around `centre` (facing `facingAngle`), pulled in front of walls (the view previews it)
    Vec3 squadSlot(Simulation& sim, Vec3 centre, int32_t facingAngle, int i, int n, Real memberRadius) const;
    // what the sim makes of raw input (clients use it to avoid sending commands that change nothing)
    direct_control::Input requantize(direct_control::Input in) const { return requantize(rules_, in); }
    static direct_control::Input requantize(const DirectControlRules& r, direct_control::Input in);
    static Vec3 direction(int32_t angle);                // unit vector of a binary-turn angle
    static int32_t angleOf(Vec3 dir);                    // binary-turn angle of a ground direction (0 for a zero vector)
    // Read-only (client aim assist, docs/direct-control.md): what the hero of `player` could shoot now by the manual-aim
    // rules (hostile, alive, visible, a layer its weapons hit, line of fire) within `range` (0: aim range, else the
    // weapon range), sorted by handle. Empty without a hero on the map (dead, at the wheel).
    struct AimCandidate { Entity e; Vec3 pos; Real dist; };
    std::vector<AimCandidate> aimCandidates(Simulation& sim, uint8_t player, Real range = {}) const;

    // rules "topDown" with type names resolved against `typeIds` (throws readable errors)
    static DirectControlRules parse(const Json& j, const std::vector<std::string>& typeIds);

private:
    void adopt(Simulation& sim, DirectControlPilot& p, Entity e);
    void respawnAndAdopt(Simulation& sim, DirectControlStore& st);
    void moveHero(Simulation& sim, DirectControlPilot& p);
    void tickSquad(Simulation& sim, DirectControlPilot& p, uint8_t player);
    void adoptSquad(Simulation& sim, DirectControlStore& st);
    void tickCasts(Simulation& sim, DirectControlPilot& p);
    bool requestCast(Simulation& sim, DirectControlPilot& p, const DirectControlCast& c);   // windup or cast now
    void castNow(Simulation& sim, DirectControlPilot& p, const DirectControlCast& c);
    void doEscape(Simulation& sim, DirectControlPilot& p, uint8_t player, Vec3 to);
    void freeFire(Simulation& sim, DirectControlPilot& p, uint8_t owner);
    Vec3 walkDir(Simulation& sim, Entity hero, Vec3 to) const;   // straight when walkable, else the next path waypoint
    bool bodyLine(Simulation& sim, Vec3 from, Vec3 to, Real radius, uint8_t layer) const;   // the centre line and both body edges walkable
    bool holds(Simulation& sim, Entity hero, int index) const;   // a hold ability (repeats while pressed)
    bool walkable(Simulation& sim, Vec3 from, Vec3 to, Real radius, uint8_t layer, Vec3* stop) const;   // straight walk; stop: before the first block
    void aimHero(Simulation& sim, DirectControlPilot& p, uint8_t player);
    bool validTarget(Simulation& sim, Entity hero, uint8_t owner, Entity cand, Real range, Vec3 coneDir, Real coneCos, Real* dist) const;
    bool lineOfFire(Simulation& sim, Vec3 from, Entity target) const;
    Real weaponRange(Simulation& sim, Entity hero) const;
    GameHost* m_ = nullptr;
    DirectControlRules rules_;
};

} // namespace aiverse::game
