// Recording a lockstep match on a client: the part of the match that can no longer change, as a Replay.
//
// A client runs ahead of confirmation (rollback), so its live simulation may hold predicted ticks. The recording
// stops at the newest checksum the client sent (a state that is final and that the server compared), takes only
// the commands executed before that tick and the sent checksums, so `aiverse_headless --replay` (or the game's
// replay player) verifies it bit for bit. Used for the match replay slot and for the replay saved on a desync.
#pragma once
#include <string>
#include "../../sim/Replay.h"

namespace aiverse {
class Simulation;
}

namespace aiverse::net {
class RollbackSession;
}

namespace aiverse::net::lockstep {

// What the replay must name to rebuild the match (the game knows its module, rules and map).
struct ReplaySource {
    std::string module, rulesPath, mapPath;
    uint64_t dataHash = 0;
};

// The confirmed part of the match so far. endTick = 0 (no commands) before the first sent checksum.
Replay recordMatch(const Simulation& sim, const RollbackSession& session, const ReplaySource& source,
                   uint32_t checksumInterval);

} // namespace aiverse::net::lockstep
