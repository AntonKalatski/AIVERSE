// Replay = setup parameters + command stream + periodic checksums.
// The same format is what a lockstep client would log; a checksum mismatch pinpoints the
// first tick where two machines (or two builds) diverged.
//
// Version 2 records the numeric mode (docs/numeric-mode.md) and the build that recorded the replay. A deterministic
// replay plays on any deterministic build of the same game data; a float replay only on the same build id (same
// engine version, compiler, platform and mode), because float results may differ between builds and machines.
// Version 1 files (before numeric modes) are deterministic.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#include "Command.h"
#include "../core/NumericMode.h"

namespace aiverse {

struct Replay {
    static constexpr uint32_t kMagic = 0x50525452; // "RTRP"
    static constexpr uint32_t kVersion = 2;   // 2: numericMode + buildId

    std::string module;
    std::string rulesPath, mapPath;
    uint64_t dataHash = 0;     // hash of rules+map text: playback refuses mismatching data
    uint64_t seed = 0;
    uint32_t tickRate = 20;
    uint32_t inputDelay = 2;
    uint32_t endTick = 0;
    uint64_t finalChecksum = 0;
    uint32_t checksumInterval = 20;
    std::vector<Command> commands;
    std::vector<std::pair<uint32_t, uint64_t>> checksums; // (tick, checksum)
    uint32_t version = kVersion;              // layout encode() writes; decode() keeps the file's (byte-exact round trip)
    NumericMode numericMode = kNumericMode;   // of the recording build
    std::string buildId = currentBuildId();   // of the recording build

    // The build this code was compiled into: "aiverse-<version>|<compiler>|<os>-<arch>|<numeric mode>".
    static std::string currentBuildId();
    // Whether this build can play the replay back bit for bit; `why` gets the reason when it cannot.
    bool playableHere(std::string* why = nullptr) const;

    std::string encode() const;
    bool decode(const std::string& bytes, std::string* err = nullptr);
    bool save(const std::string& path) const;
    bool load(const std::string& path, std::string* err = nullptr);
};

uint64_t hashFileContents(const std::vector<std::string>& paths);
// The data a match depends on: rules.json, every file it includes (engine/data/JsonCompose.h), then the map.
uint64_t hashGameData(const std::string& rulesPath, const std::string& mapPath);

} // namespace aiverse
