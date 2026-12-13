// Build-time numeric mode of the simulation (owner rule 2026-12-12: fixed point is optional per project).
// CMake AIVERSE_NUMERIC_MODE=deterministic|float defines AIVERSE_NUMERIC_FLOAT=0|1 for every target of the build:
// engine, game and plugins must agree (Real has a different layout per mode). game.json simulation.numericMode is
// the project's choice; see skills/workflow/aiverse-release-build/SKILL.md step 3e.
#pragma once

#ifndef AIVERSE_NUMERIC_FLOAT
#define AIVERSE_NUMERIC_FLOAT 0
#endif

namespace aiverse {

enum class NumericMode : unsigned char { Deterministic = 0, Float = 1 };

inline constexpr NumericMode kNumericMode = AIVERSE_NUMERIC_FLOAT ? NumericMode::Float : NumericMode::Deterministic;

// True when results are bit-identical on every machine and build (lockstep, rollback over inputs, cross-machine
// replays and checksums are allowed).
inline constexpr bool kDeterministicSimulation = kNumericMode == NumericMode::Deterministic;

inline constexpr const char* numericModeName(NumericMode m) { return m == NumericMode::Float ? "float" : "deterministic"; }

} // namespace aiverse
