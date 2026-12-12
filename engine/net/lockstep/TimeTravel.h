// Time-travel debugger for replays (docs/time-travel.md): open a replay, move to any tick, look at the simulation
// state there, and find where two runs part.
//
//   ReplaySession          one replay opened for stepping back and forth (ReplayKeyframes: back from the nearest
//                          keyframe, forward by stepping); state at the current tick as per-section values with
//                          component labels (Simulation::checksumSections with captureValues)
//   findFirstDivergence    two replays of one match (same data and seed: a client recording and the server replay,
//                          two clients, two builds of a deterministic replay) stepped side by side; the first tick
//                          whose checksums differ, then the sections, components and values that differ there
//   ChecksumTrace          per-tick checksums of one machine's run, compared with another machine's run of the same
//                          replay (compareTrace): the exact first divergent tick across machines, not only the
//                          replay's checkpoint interval; the components then come from two desync reports at that tick
//   checkRestore           hidden-state check: does a snapshot restore (rollback, seeking) or a save/load reproduce the
//                          straight run? The first tick where it does not names state kept outside the World / save
//
// Diagnosis only: nothing here feeds gameplay. Works in both numeric modes (a float replay plays only on the build
// that recorded it, Replay::playableHere). GPU-TWIN: exempt — control/IO: snapshot bookkeeping, checksum comparison
// and report building; the stepping it drives is the normal simulation with its own twins.
#pragma once
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "Desync.h"
#include "../../sim/Replay.h"
#include "../../sim/ReplayKeyframes.h"

namespace aiverse {
class Simulation;
}

namespace aiverse::net::lockstep {

class ReplaySession {
public:
    ReplaySession();
    ~ReplaySession();
    ReplaySession(const ReplaySession&) = delete;
    ReplaySession& operator=(const ReplaySession&) = delete;

    // Builds the simulation from the replay's setup and schedules every recorded command. keyInterval / maxKeys
    // bound the keyframe memory (ReplayKeyframes thins them when the replay is long).
    bool open(const Replay& rep, const SimFactory& make, std::string* err = nullptr, uint32_t keyInterval = 100,
              size_t maxKeys = 64);
    bool isOpen() const { return sim_ != nullptr; }
    void close();

    const Replay& replay() const { return rep_; }
    Simulation& sim() { return *sim_; }
    uint32_t tick() const;
    uint32_t endTick() const { return rep_.endTick; }
    size_t keyframes() const { return keys_.size(); }

    // Moves to `tick` (clamped to the replay's end). Returns false when the session is not open.
    bool seek(uint32_t tick);
    bool step(int64_t delta);

    uint64_t checksum();
    // The checksum the recording machine wrote for the current tick, when the replay has a checkpoint here.
    std::optional<uint64_t> recordedChecksum() const;
    // State at the current tick, as a desync report (dataHash / seed of the replay, label set).
    DesyncReport capture(int detail = 2, bool withValues = true, bool keepState = false);
    // Recorded commands executing in [from, to].
    std::vector<Command> commandsIn(uint32_t from, uint32_t to) const;

private:
    Replay rep_;
    SimFactory make_;
    std::unique_ptr<Simulation> sim_;
    ReplayKeyframes keys_;
};

struct Divergence {
    bool comparable = true;            // same game data and seed
    std::string problem;
    bool diverged = false;
    uint32_t tick = 0;                 // first tick whose checksums differ (when diverged)
    uint32_t lastEqualTick = 0;        // newest compared tick before it with equal checksums
    uint32_t comparedTicks = 0;        // ticks whose checksums were compared
    uint64_t checksumA = 0, checksumB = 0;
    bool hasDiff = false;              // diff is filled (both states were available here)
    DesyncDiff diff;                   // sections, components and values that differ at `tick`
};

constexpr uint32_t kToEnd = std::numeric_limits<uint32_t>::max();

// Steps both sessions from `from` to min(to, both ends) and compares checksums every `stride` ticks; on the first
// mismatch narrows back to the exact tick (keyframes) and diffs the state there at `detail` with values.
Divergence findFirstDivergence(ReplaySession& a, ReplaySession& b, uint32_t from = 0, uint32_t to = kToEnd,
                               uint32_t stride = 1, int detail = 2);

struct ChecksumTrace {
    static constexpr uint32_t kMagic = 0x43525454;   // "TTRC"
    static constexpr uint32_t kVersion = 1;
    uint64_t dataHash = 0, seed = 0;
    std::string buildId = Replay::currentBuildId();
    std::string label;
    uint32_t startTick = 0;            // checksums[i] is the checksum at tick startTick + i
    std::vector<uint64_t> checksums;

    std::string encode() const;
    bool decode(const std::string& bytes, std::string* err = nullptr);
    bool save(const std::string& path) const;
    bool load(const std::string& path, std::string* err = nullptr);
};

// Checksums of every tick in [from, min(to, end)] of the session's replay (the session ends at the last tick).
ChecksumTrace traceReplay(ReplaySession& s, uint32_t from = 0, uint32_t to = kToEnd);
// This machine's run against another machine's trace. On a mismatch the session stays at the divergent tick, so a
// desync report captured there (capture()) can be compared with the other machine's report at the same tick.
Divergence compareTrace(ReplaySession& s, const ChecksumTrace& other);

enum class RestoreKind : uint8_t { Snapshot, Save };   // saveState/loadState (rollback, seeking) | serialize/deserialize
struct RestoreCheck {
    bool ok = true;
    std::string problem;               // the restore itself failed (deserialize error)
    uint32_t restoredAt = 0;           // tick of the restore whose continuation diverged
    Divergence divergence;             // first divergent tick after it; diff: straight run (A) vs restored run (B)
    uint32_t restores = 0;             // restores checked
};
// Runs the replay straight (A) and, every `every` ticks, restores a second simulation (B) from A's state and steps
// both `window` ticks comparing checksums. Stops at the first divergence.
RestoreCheck checkRestore(const Replay& rep, const SimFactory& make, RestoreKind kind, uint32_t every = 100,
                          uint32_t window = 20, uint32_t to = kToEnd, int detail = 2);

} // namespace aiverse::net::lockstep
