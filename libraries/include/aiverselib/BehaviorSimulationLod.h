#pragma once
#include "engine/mechanics/world/SimulationLod.h"
#include <cstdint>
#include <optional>

namespace aiverse::lib {

// Optional cadence metadata for the EXISTING shared AI grant scheduler.
// No independent world distance thresholds, clock, work queue or commands.
struct AiDecisionLod {
    world::SimulationLodTier tier{world::SimulationLodTier::Hot};
    std::uint32_t period{1},sampleTick{},lastGrantTick{};
    bool sampled{},granted{},promoted{};
};
inline bool validAiDecisionLod(const AiDecisionLod& s) {
    return static_cast<unsigned>(s.tier)<=static_cast<unsigned>(world::SimulationLodTier::Cold) &&
        s.period>=1 && s.period<=120 &&
        (s.tier!=world::SimulationLodTier::Hot || s.period==1) &&
        (s.sampled || (s.tier==world::SimulationLodTier::Hot && s.period==1 && !s.sampleTick && !s.promoted)) &&
        (s.granted || !s.lastGrantTick);
}
// Host supplies nearest authoritative observer distance in canonical cells,
// and critical status from actual gameplay. Missing distance/identity or
// invalid/disabled config conservatively uses the existing HOT policy.
inline bool sampleAiDecisionLod(AiDecisionLod& s,const world::SimulationLodConfig& config,
    std::optional<std::uint64_t> distance,std::uint64_t stableId,std::uint32_t now,bool critical=false) {
    if (!validAiDecisionLod(s) || (s.sampled && now<=s.sampleTick) ||
        (s.granted && now<=s.lastGrantTick)) return false;
    const auto decision=distance?world::simulationLodDecisionForDistance(config,*distance,stableId,now,critical):
        world::SimulationLodDecision{};
    // Faster tier changes request a visit as soon as the shared budget allows.
    // The request remains pending even if the global budget is saturated.
    if (s.sampled && (decision.period<s.period ||
        static_cast<unsigned>(decision.tier)<static_cast<unsigned>(s.tier))) s.promoted=true;
    s.tier=decision.tier;s.period=decision.period;s.sampleTick=now;s.sampled=true;
    return true;
}
// Use canonical tier/period, but not one-tick modulo phases: a missed phase
// must remain due under a limited shared budget. Uninitialized actors get an
// initial visit; stale samples fail HOT rather than silently sleeping actors.
inline bool aiDecisionDue(const AiDecisionLod& s,std::uint32_t now) {
    if (!validAiDecisionLod(s) || !s.sampled || s.sampleTick!=now) return true;
    if (!s.granted || now<s.lastGrantTick) return true;
    if (now==s.lastGrantTick) return false;
    return s.promoted || now-s.lastGrantTick>=s.period;
}
// Called exactly once when the existing scheduler reserves credits.
// This is grant cadence, not proof the decision was evaluated or committed.
inline bool noteAiDecisionGrant(AiDecisionLod& s,std::uint32_t now) {
    if (!validAiDecisionLod(s) || (s.granted && now<=s.lastGrantTick) ||
        (s.sampled && now<s.sampleTick)) return false;
    s.granted=true;s.lastGrantTick=now;s.promoted=false;
    return true;
}
} // namespace aiverse::lib
