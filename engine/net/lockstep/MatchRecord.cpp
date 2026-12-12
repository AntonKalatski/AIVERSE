#include "MatchRecord.h"
#include "../Rollback.h"
#include "../../sim/Simulation.h"

namespace aiverse::net::lockstep {

Replay recordMatch(const Simulation& sim, const RollbackSession& session, const ReplaySource& source,
                   uint32_t checksumInterval) {
    Replay rep;
    rep.module = source.module; rep.rulesPath = source.rulesPath; rep.mapPath = source.mapPath;
    rep.dataHash = source.dataHash;
    rep.seed = sim.config().seed;
    rep.tickRate = sim.config().tickRate;
    rep.inputDelay = sim.config().inputDelayTicks;
    rep.checksumInterval = checksumInterval;
    const auto& sums = session.confirmedChecksums();
    if (sums.empty()) return rep;
    rep.checksums = sums;
    rep.endTick = sums.back().first;
    rep.finalChecksum = sums.back().second;
    for (const auto& c : sim.executedCommands())
        if (c.tick < rep.endTick) rep.commands.push_back(c);
    return rep;
}

} // namespace aiverse::net::lockstep
