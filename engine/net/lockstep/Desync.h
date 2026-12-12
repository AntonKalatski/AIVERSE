// Desync diagnosis for lockstep matches: which part of the world diverged, not only at which tick.
//
// The server already detects a desync (different checksums for one tick, engine/net/server/ServerMatch.cpp) and
// tells every client the tick (NetEvent::Desync). A machine reproduces its own state at that tick by replaying its
// own recorded match (the same binary on the same hardware gives the same result), then writes a DesyncReport: the
// per-section hashes of Simulation::checksumSections() at that tick and, optionally, the save-state bytes. Two
// reports from two machines (or a client and the server's verdict run) are compared with diffDesync(): the first
// differing sections name the parts of the state that diverged; detail 2 also names the entities.
//
// Reports are diagnosis data, never gameplay input. GPU-TWIN: exempt — control/IO: one hashing pass on demand and a
// comparison of two short lists; nothing here runs per tick.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "../../core/Hash.h"
#include "../../sim/Replay.h"

namespace aiverse {
class Simulation;
}

namespace aiverse::net::lockstep {

struct DesyncReport {
    static constexpr uint32_t kMagic = 0x43535944;   // "DYSC"
    static constexpr uint32_t kVersion = 2;   // 2: optional per-section values and component labels

    uint32_t tick = 0;
    uint64_t checksum = 0;             // Simulation::checksum() at `tick` (the value the server compared)
    uint64_t dataHash = 0, seed = 0;   // of the match (Replay)
    std::string buildId = Replay::currentBuildId();
    std::string label;                 // who wrote it: "slot 2", "server verdict", ...
    HashSections sections;             // captureValues: values and labels per section (time-travel debugger)
    std::string state;                 // optional Simulation::serialize() bytes at `tick`

    std::string encode() const;
    bool decode(const std::string& bytes, std::string* err = nullptr);
    bool save(const std::string& path) const;
    bool load(const std::string& path, std::string* err = nullptr);
};

// Sections and (when keepState) the save state of `sim` as it is now. withValues records every hashed primitive
// per section with its component label, so a diff names the component and the value that diverged.
DesyncReport captureDesync(Simulation& sim, int detail = 2, bool keepState = false, bool withValues = false);

// Builds a simulation from a replay's setup (module, rules, map, seed); the caller knows its game modules.
using SimFactory = std::function<std::unique_ptr<Simulation>(const Replay&)>;
// Replays `rep` up to `tick` (clamped to rep.endTick) on this machine and captures the report there.
// Returns false with `err` when the replay cannot be played here (Replay::playableHere) or the factory fails.
bool captureDesyncFromReplay(const Replay& rep, uint32_t tick, const SimFactory& make, DesyncReport& out, int detail = 2,
                             bool keepState = false, std::string* err = nullptr, bool withValues = false);

struct SectionDiff {
    enum class Kind : uint8_t { Changed, OnlyA, OnlyB };
    Kind kind = Kind::Changed;
    std::string name;
    uint64_t id = 0;
    uint64_t hashA = 0, hashB = 0;
    // When both reports captured values (Changed sections only): the first differing primitive.
    bool hasValue = false;
    uint32_t valueIndex = 0, valuesA = 0, valuesB = 0;
    std::string label;                 // its component label ("" when the module names none)
    HashSections::Value valueA, valueB;
};

struct DesyncDiff {
    bool comparable = true;            // same tick, data and seed
    std::string problem;               // why not comparable
    bool checksumsDiffer = false;
    std::vector<SectionDiff> sections; // in A's order, then B-only entries
};

// Sections are matched by (name, id); repeated names keep their order.
DesyncDiff diffDesync(const DesyncReport& a, const DesyncReport& b);
// Text of one captured value: "12.5" (fixed / float), "-3", "7", "str#1f2e" / "bytes[12]#..".
std::string formatHashValue(const HashSections::Value& v);
// Human-readable summary (first section first), at most `limit` lines of sections.
std::string formatDesyncDiff(const DesyncDiff& d, size_t limit = 40);

} // namespace aiverse::net::lockstep
