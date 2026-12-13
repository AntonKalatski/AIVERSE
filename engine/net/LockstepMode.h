// Lockstep needs the deterministic numeric mode (owner rule 2026-12-12, docs/numeric-mode.md).
//
// Lockstep and rollback over inputs re-run the same simulation on every machine and compare checksums; that only
// works when results are bit-identical, i.e. in the deterministic (fixed point) build. A float build of the engine
// still compiles the lockstep code, but refuses to run it with a clear error instead of desyncing later:
//   - RollbackSession throws LockstepModeError;
//   - NetClient::attach() reports NetEvent::Error "net.error.numeric_mode" and builds no session;
//   - the lockstep Server answers every Hello with ErrorCode::NumericMode;
//   - compatibilityKey() of a float build carries "|numeric:float", so matchmaking never mixes the two modes.
// Single-player and authoritative-server multiplayer (engine/net/authority) do not need this mode.
#pragma once
#include <stdexcept>
#include <string>
#include "../core/NumericMode.h"

namespace aiverse::net {

inline constexpr bool lockstepSupported(NumericMode mode = kNumericMode) { return mode == NumericMode::Deterministic; }

inline std::string lockstepRefusal(NumericMode mode = kNumericMode) {
    if (lockstepSupported(mode)) return {};
    return std::string("lockstep needs the deterministic numeric mode (AIVERSE_NUMERIC_MODE=deterministic, game.json "
                       "simulation.numericMode \"deterministic\"); this build is ") + numericModeName(mode);
}

struct LockstepModeError : std::runtime_error {
    explicit LockstepModeError(NumericMode mode = kNumericMode) : std::runtime_error(lockstepRefusal(mode)) {}
};

// Throws LockstepModeError unless `mode` can run lockstep.
inline void requireLockstepMode(NumericMode mode = kNumericMode) { if (!lockstepSupported(mode)) throw LockstepModeError(mode); }

} // namespace aiverse::net
