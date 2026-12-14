#pragma once
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include <cstdint>

namespace aiverse::lib::mechanics {

enum class WeaponAttackPhase : uint8_t { Idle, Windup, Recovery };
struct AttackTimingState {
    WeaponAttackPhase phase = WeaponAttackPhase::Idle;
    Entity target = kNullEntity;
    Real remaining{};
};

inline void beginAttackWindup(AttackTimingState& state, Entity target, Real duration) {
    state = {WeaponAttackPhase::Windup, target, duration};
}
// Float mode: a timer left with less than a nanosecond is rounding noise of summed
// tick lengths (0.05 * 6 != 0.3 in binary), so it counts as elapsed. Exact in the
// deterministic mode.
inline Real attackTimerLeft(Real remaining, Real available) {
    const Real left = fxMax(Real{}, remaining) - available;
    if constexpr (!kDeterministicSimulation) { if (left <= realFromDouble(1e-9)) return Real{}; }
    return fxMax(Real{}, left);
}
struct AttackPhaseStep { bool complete; Real unused; };
inline AttackPhaseStep consumeAttackPhase(AttackTimingState& state, Real elapsed) {
    const Real available = fxMax(Real{}, elapsed);
    const Real left = attackTimerLeft(state.remaining, available);
    const Real consumed = fxMax(Real{}, fxMax(Real{}, state.remaining) - left);
    state.remaining = left;
    return {state.remaining == Real{}, fxMax(Real{}, available - consumed)};
}
inline bool advanceAttackPhase(AttackTimingState& state, Real elapsed) {
    return consumeAttackPhase(state, elapsed).complete;
}
struct AttackRestStep { Real available; bool recoveryCompleted; };
// Cooldown and recovery run concurrently after release. A subsequent windup
// starts only after both end; elapsed time is consumed exactly once.
inline AttackRestStep consumeAttackRest(AttackTimingState& state, Real& cooldown, Real elapsed) {
    const Real available = fxMax(Real{}, elapsed);
    const bool recovering = state.phase == WeaponAttackPhase::Recovery;
    const Real wait = fxMax(fxMax(Real{}, cooldown), recovering ? state.remaining : Real{});
    const Real waitLeft = attackTimerLeft(wait, available);
    const Real consumed = fxMax(Real{}, wait - waitLeft);
    cooldown = attackTimerLeft(cooldown, consumed);
    bool completed = false;
    if (recovering) {
        completed = consumeAttackPhase(state, consumed).complete;
        if (completed) state = {};
    }
    return {fxMax(Real{}, available - consumed), completed};
}
inline bool cancelAttackWindup(AttackTimingState& state) {
    if (state.phase != WeaponAttackPhase::Windup) return false;
    state = {};
    return true;
}
inline void commitAttackRelease(AttackTimingState& state, Real backswing) {
    state = backswing > Real{} ? AttackTimingState{WeaponAttackPhase::Recovery, state.target, backswing} : AttackTimingState{};
}

} // namespace aiverse::lib::mechanics
