// game.json "multiplayer" / "simulation.numericMode" check for the lockstep module (Lockstep.h). Header-only, no
// network code: build tools, Studio and MCP use it to refuse a lockstep project without the deterministic mode.
#pragma once
#include <cstdint>
#include <string>
#include "../../core/NumericMode.h"
#include "../../data/Json.h"

namespace aiverse::net::lockstep {

enum class MultiplayerMode : uint8_t { None, Lockstep, Authoritative };

inline const char* multiplayerModeName(MultiplayerMode m) {
    return m == MultiplayerMode::Lockstep ? "lockstep" : m == MultiplayerMode::Authoritative ? "authoritative" : "none";
}

struct ProjectMultiplayer {
    MultiplayerMode mode = MultiplayerMode::None;
    bool numericModeSet = false;                   // game.json names simulation.numericMode
    NumericMode numericMode = NumericMode::Float;  // the project default when unset
    std::string error;                             // empty = valid
    bool ok() const { return error.empty(); }
};

// Reads and checks game.json's multiplayer / simulation blocks (see the header comment).
inline ProjectMultiplayer checkProjectMultiplayer(const Json& game) {
    ProjectMultiplayer r;
    const Json& sim = game["simulation"];
    const std::string numeric = sim["numericMode"].isNull() ? std::string() : sim["numericMode"].str();
    if (!numeric.empty()) {
        r.numericModeSet = true;
        if (numeric == "deterministic") r.numericMode = NumericMode::Deterministic;
        else if (numeric == "float") r.numericMode = NumericMode::Float;
        else { r.error = "simulation.numericMode must be \"deterministic\" or \"float\", not \"" + numeric + "\""; return r; }
    }
    const Json& mp = game["multiplayer"];
    if (mp.isNull()) return r;
    if (!mp.isObject()) { r.error = "multiplayer must be an object: {\"mode\": \"lockstep\" | \"authoritative\"}"; return r; }
    const std::string mode = mp["mode"].isNull() ? std::string() : mp["mode"].str();
    if (mode.empty() || mode == "none") return r;
    if (mode == "authoritative") { r.mode = MultiplayerMode::Authoritative; return r; }
    if (mode != "lockstep") { r.error = "multiplayer.mode must be \"lockstep\" or \"authoritative\", not \"" + mode + "\""; return r; }
    r.mode = MultiplayerMode::Lockstep;
    if (!r.numericModeSet)
        r.error = "multiplayer.mode \"lockstep\" needs simulation.numericMode \"deterministic\" set explicitly (the project default is float)";
    else if (r.numericMode != NumericMode::Deterministic)
        r.error = "multiplayer.mode \"lockstep\" needs simulation.numericMode \"deterministic\"; float results differ between machines";
    return r;
}

} // namespace aiverse::net::lockstep
