// Agent playtest on the GameCore host (docs/playtest.md): the "playtest.intent" diagnostic source (which units are
// trying to move where, the map rectangle and blocked cells for frames) and one bot match with the shared observer.
// Bots are ComputerPlayer seats; they act only through Simulation::submit, the player command stream.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include "../playtest/Playtest.h"
#include "../sim/Replay.h"

namespace aiverse::game {
class GameCore;

// Called from GameCore::setup on grid maps (before setup completes). Read-only, not hashed, not persisted.
void registerPlaytestIntent(Simulation& sim, GameCore& core);

struct PlaytestMatchOptions {
    double seconds = 900;            // game-time limit
    int difficulty = 1;              // 0 easy, 1 normal, 2 hard (ComputerPlayer think rate)
    playtest::Config observer;
    // Replay header (paths as the caller wants them recorded, e.g. project-relative).
    std::string module = "game", rulesPath, mapPath;
    uint64_t dataHash = 0;
    // Fresh simulation with the same rules / map / seed: the recorded commands are re-simulated in it after the match
    // and a different final checksum is a "nondeterministic" incident. Empty: no check.
    std::function<std::unique_ptr<Simulation>()> makeTwin;
    // Every game second (progress lines, partial replay flush for crash localisation).
    std::function<void(Simulation&, const Replay&)> onSecond;
};

struct PlaytestMatchResult {
    Json run;                        // Observer::toJson + "seed", "winner", "checksum", "deterministic"
    std::vector<playtest::Frame> frames;
    Replay replay;
};

// Slots the map marks as scripted sides ("waves" / "monsters"): they legitimately never command.
std::vector<uint8_t> passiveSlotsOfMap(const Json& map);

// Plays sim (already set up) to a result or the time limit with bots in every slot. Exceptions from the simulation or a
// bot become a "crash" incident (the run stops there); new script errors become "script-error" incidents.
PlaytestMatchResult runPlaytestMatch(Simulation& sim, uint64_t seed, const PlaytestMatchOptions& o, const std::string& framePrefix = "frames/");

} // namespace aiverse::game
