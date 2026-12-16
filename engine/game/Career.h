// Careers (agent-gta2): paths a player follows side by side, each with its own ranks. rules "careers" (docs/careers.md).
//
// A career is a ladder of ranks; a rank is reached at a number of points and brings perks (plain names that
// scripts and other systems ask about: "hotwire", "siren", "bulk_discount"). A player may be on several careers at
// once; points are counted per career. Who earns points and for what is the game's business (scripts call
// career.add): the engine keeps the ladder, the membership and the perks. Open careers are joined by the player's
// own command (kCmdCareer), the others only by a script (a gang takes you in, you do not sign up).
//
// State lives in the CareerStore world resource: hashed, saved, copied by rollback snapshots. Games without the
// block keep their checksums and save layout.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../data/Json.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

struct CareerRank {
    std::string name;
    Real points;                        // reached at this many
    std::vector<std::string> perks;      // gained here, kept on higher ranks
};

struct CareerType {
    std::string id, name;
    bool open = false;                   // the player may join and leave by command
    std::string office;                  // kind of premises (rules "commerce") where one signs up; "" anywhere
    std::vector<CareerRank> ranks;       // ascending points, the first at 0
};

struct CareerRules {
    bool enabled = false;
    std::vector<CareerType> careers;     // sorted by id
};

struct CareerProgress {
    bool joined = false;
    Real points;
};

// Per-side career progress: a component on the seat entities (ECS-only E1.4), see sideOf<SideCareer>().
struct SideCareer {
    std::vector<CareerProgress> careers;   // [career]
};
// Marks a match with careers; the progress itself is SideCareer on each side.
struct CareerStore {
    uint8_t active = 1;
};

enum class CareerOp : uint8_t { None, Join, Leave };
inline int64_t careerPack(CareerOp op, int career) { return int64_t(op) | int64_t(career) << 8; }

// Careers as ECS (E3.2): the rules are the CareerRules resource (present only when the rules have "careers"),
// the progress is SideCareer on the seats; everything else is a free function. Null rules: every query is empty.
CareerRules parseCareers(const Json& j);                        // throws readable errors
void setupCareers(Simulation& sim, const Json& rulesJson);      // sets or erases CareerRules / CareerStore
const CareerRules* careerRules(const World& w);                 // null: the game has no careers
bool careerCommand(Simulation& sim, const Command& cmd);        // true: kCmdCareer handled
void hashCareers(Simulation& sim, Hasher& h);
void ioCareers(Simulation& sim, Archive& a);

int careerIndex(const World& w, const std::string& id);         // -1: unknown
const CareerProgress* careerProgress(const World& w, uint8_t player, int career);
int careerRank(const World& w, uint8_t player, int career);     // rank index, -1: not on this career
bool careerHasPerk(const World& w, uint8_t player, const std::string& perk);
// simulation code only
bool careerJoin(World& w, uint8_t player, int career);          // false: already in, or unknown
bool careerLeave(World& w, uint8_t player, int career);         // the points are lost
int careerAdd(World& w, uint8_t player, int career, Real points);   // ranks gained (negative: lost); 0 when not joined
// A player's careers as data that outlives the match (a server keeps it with his account): {"police": raw points}.
// load replaces what the slot has (unknown careers are skipped); clear empties the slot for the next player.
Json careerSave(const World& w, uint8_t player);
void careerLoad(World& w, uint8_t player, const Json& data);
void careerClear(World& w, uint8_t player);

} // namespace aiverse::game
