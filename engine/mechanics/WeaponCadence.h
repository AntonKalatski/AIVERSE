// Fixed-point sub-tick cadence policy. No game or ECS ownership dependency.
#pragma once
#include "engine/core/Fixed.h"
#include <cstdint>

namespace aiverse::lib::mechanics {
inline constexpr uint32_t kMaxCadenceShotsPerTick = 32;

// A ready weapon has no accumulated credit. Only crossing zero from an
// outstanding cooldown earns the remainder of this simulation tick.
inline Real advanceWeaponCadence(Real remaining, Real elapsed, bool precise) {
    if (remaining <= Real{}) return Real{};
    const Real next = remaining - fxMax(Real{}, elapsed);
    return precise ? next : fxMax(Real{}, next);
}
inline bool cadenceReady(Real remaining) { return remaining <= Real{}; }
// Only call after the owner accepts a shot (ammo, target, charge, etc.).
inline Real acceptCadenceShot(Real remaining, Real period, bool precise) {
    return precise ? remaining + period : period;
}
// Discard unused credit at the tick boundary (blocked, idle or budget exhausted).
inline Real finishWeaponCadence(Real remaining) { return fxMax(Real{}, remaining); }
} // namespace aiverse::lib::mechanics
