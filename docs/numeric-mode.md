# Numeric mode: optional fixed point

Owner rule (2026-12-12): fixed point is optional. It only makes sense where several machines re-run the same
simulation from inputs. Rule text: `docs/agents/contracts/architecture-common.md`, GPU twin section.

## Modes

| Mode | `Real` is | Use when | GPU twin check |
|---|---|---|---|
| `deterministic` | `Fixed` (Q47.16 in int64) | lockstep multiplayer, rollback over inputs (`engine/net/Rollback.h`), input replays / checksums shared between machines, server re-simulation of a player's input, worlds rebuilt from a seed or command log on another device | bit for bit (`engine/spatial/GpuFixedPoint.h`) |
| `float` (project default) | `FloatReal` (double) | single-player games, multiplayer with an authoritative server, everything else | stated tolerance |

The mode is a build-time choice for the whole build (engine, game, plugins): CMake
`-DAIVERSE_NUMERIC_MODE=deterministic|float` defines `AIVERSE_NUMERIC_FLOAT=0|1`. The project's choice lives in
`game.json` `simulation.numericMode`; the build skill asks for it (`skills/workflow/aiverse-release-build/SKILL.md`,
step 3e).

## Writing code for both modes

- Simulation code uses `Real`, `Vec2`, `Vec3` (`engine/core/Fixed.h`) and the `fx*` helpers (`fxSqrt`, `fxAbs`,
  `fxMin`, `fxMax`, `fxClamp`, `fxSinTurns`, `fxAtan2Turns`, `fxNormalize`, `fxCross`, `moveTowards`), which exist
  for both scalars.
- Constants and data: `Real::fromRatio`, `Real::fromInt`, `Real::parse`; `_fx` literals and `Fixed` values convert
  into `Real` exactly.
- Hashing and checksums: `value.bits()`, never `.raw`.
- Never touch `Fixed::raw`, `fromRaw`, `kFracBits`, `kOne` outside `engine/core`: the CTest `numeric_mode_debt`
  (`tools/numeric/check_numeric_mode.py`, debt in `tools/numeric/numeric_mode_debt.json`) fails on a new use and the
  recorded debt only shrinks.
- `Fixed` by name, `FxVec2`, `FxVec3`: only for values that must stay deterministic in every mode (network input
  quantization, data hashes, exact geometric predicates that an area keeps on integers on purpose).
- `kNumericMode` / `kDeterministicSimulation` (`engine/core/NumericMode.h`) let protocols refuse the wrong mode
  (lockstep and rollback sessions, cross-machine replays).

## Migration status

Stage 1 (core): `Real`, `FloatReal`, `BasicVec2/3`, float overloads of the core math, CMake option, both-mode test
(`numeric_mode`, `numeric_mode_float`), debt guard. The default build stays `deterministic` with bit-identical
results until the areas are migrated; a whole-engine `float` build does not compile yet.

| Area | Status |
|---|---|
| engine/core (Fixed, FixedMath) | both modes |
| engine/core (FixedMatrix, FixedQuaternion, FixedLinear, FixedQR, FixedNumerical, FixedCurves, FixedInterpolation) | Fixed only |
| protocols: Replay v2 mode + build id, network handshake, Rollback refusal | done in lockstep-module (`docs/lockstep.md`) |
| saves and hashes (Archive / Hasher codecs for FloatReal, save version 15 records the mode, deterministic builds refuse float saves) | done (4.0.0) |
| whole engine in float (rename Fixed -> Real with `tools/numeric/migrate_to_real.py`, representation debt, float test gating), NAV and SPATIUM included | 4.1.0 |
| Studio / MCP project setting, aiversebuild `--numeric-mode` | 4.1.0 |

Plan and audit: https://claude.ai/artifact/JkMuke1F8P2BnvbLkHkJed
