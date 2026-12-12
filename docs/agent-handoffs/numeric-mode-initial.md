# numeric-mode — handoffs

## Stage 1: core scalar, build option, guard (stage commit `eb811853422658376675eb4baf20f4b6feb2a6b4`, branch `claude/project-thread-89lirq`)

Owner: core (thread "Сделать fixed point опциональным"). Owner decision 2026-12-12: build-time numeric mode per
project, float by default; deterministic fixed point only for lockstep / rollback over inputs / cross-machine input
replays and checksums. Plan and audit: https://claude.ai/artifact/JkMuke1F8P2BnvbLkHkJed, docs/numeric-mode.md.

- Architecture/API: `engine/core/NumericMode.h` (`NumericMode`, `kNumericMode`, `kDeterministicSimulation`,
  macro `AIVERSE_NUMERIC_FLOAT`). `engine/core/Fixed.h`: `Fixed::bits()`; `FloatReal` (double, Fixed-compatible
  interface, implicit exact conversion from Fixed, explicit `toFixed`); `Real` = Fixed | FloatReal;
  `BasicVec2/3<S>` with `Vec2/Vec3` (Real), `FxVec2/3`, `FloatVec2/3`; float overloads of fxAbs/Min/Max/Clamp/Sqrt,
  moveTowards. `engine/core/FixedMath.h`: float overloads of turn trig, fxNormalize, fxCross (Fixed versions now
  take FxVec3). CMake `AIVERSE_NUMERIC_MODE=deterministic|float` (default deterministic until the areas migrate).
- Guard: CTest `numeric_mode_debt`, `tools/numeric/check_numeric_mode.py`, debt `tools/numeric/numeric_mode_debt.json`
  (baseline rewritten on the merged tree: 421 files, 3584 uses of raw/fromRaw/kFracBits/kOne outside engine/core, including SPATIUM sphere code that landed in parallel; only shrinks, `--lower`).
- Tests: CTest `numeric_mode`, `numeric_mode_float` (`tests/numeric_mode_test.cpp`).
- Changed paths: CMakeLists.txt, engine/core/{Fixed.h,Fixed.cpp,FixedMath.h,FixedMath.cpp,NumericMode.h},
  tests/numeric_mode_test.cpp, tools/numeric/*, docs/numeric-mode.md, docs/features/numeric-mode.json,
  docs/agents/feature-policy.json, docs/devlog/systems.json (ecs/fixed-point-optional in-progress).
- Evidence (real, Linux cloud, GCC 13 / Clang): docs/evidence/numeric-mode-stage1-linux.json (both modes, -Werror,
  portable 128-bit mul path, guard) and docs/evidence/numeric-mode-stage1-unit-tests.json (deterministic build,
  aiverse_tests 279625 checks, 0 failed, all determinism/replay goldens). Every engine translation unit (2199) passed
  -fsyntax-only in the deterministic build; failures there were only missing generated third-party headers (spirv,
  grpc), none from this change. NOT RUN: Mac quick gate, MSVC, Android, iOS, web, GPU backends.
- Risks: Fixed.h now includes <bit>, <cmath>, <limits>. A whole-engine float build does not compile yet (expected).
- Next: stage 2, migrate .raw/kFracBits users area by area (debt counter), starting with engine/core matrices and
  engine/sim; stage 3 protocol mode tags (Replay, saves, handshake, Rollback refusal). NAV/SPATIUM via coordinator.

## Stage 2a: save/hash codecs for the float mode (stage commits `608b2b91`, `8a4bbced756a99996e184973c560bcbbdd84f0aa`)

Owner decision 2026-12-12 11:44: 4.0.0 ships the core and saves; the whole engine in float is 4.1.0
(roadmap ecs/fixed-point-float-engine).

- `engine/core/Archive.h`: `Archive::numericMode` (mode of the bytes; readers set it from their header);
  `io(Archive&, FloatReal&)` writes IEEE bits, reads a deterministic stream from Q47.16 raw exactly; generic
  `io` for `BasicVec2/3`. Fixed stays raw in every mode, so a deterministic build must refuse float data.
- `engine/core/Hash.h`: `Hasher::fx(FloatReal)` (bits), `v3` generic over `BasicVec3<S>`. Deterministic bytes unchanged.
- Guard owners now include Archive.h and Hash.h (core codecs); debt 419 files / 3582 uses.
- `tools/numeric/migrate_to_real.py`: mechanical Fixed -> Real rename (skips comments, strings, enumerators,
  qualified names). Dry run: ~12.8k renames in ~720 files. Not applied (4.1.0).
- Evidence: docs/evidence/numeric-mode-stage2a-linux.json (both modes incl. Archive round trip and
  deterministic-stream -> FloatReal conversion). Every engine TU (1554, third-party/grpc excluded) passed
  -fsyntax-only in the deterministic build with these headers. Float-build probe before the rename: ~45% of TUs fail
  (explicit Fixed receiving Real), as expected for 4.1.0.
- Next (4.0.0, after lockstep L2 / PR 458 lands in main): save header records the mode (float builds write
  version 15 with a mode byte, deterministic keeps <= 14 and refuses float saves), PersistentEcs nested archives
  inherit `numericMode`, Simulation/GameCore hashes and Command point encoding via bits()/Archive.

## Stage 2b: numeric mode in saves (stage commit `62cf6ee4a15d10c9aa5f96eaec50af994a4a4b32`)

- `engine/sim/Simulation.cpp`: `kSaveVersion` 15; float builds write version >= 15 with a mode byte after the tick
  rate; deterministic builds keep writing <= 14 (bytes, checksums and replays unchanged). The reader sets
  `Archive::numericMode` from the header (older saves: deterministic), refuses a float save in a deterministic build
  with a clear error, rejects an unknown mode byte, and skips the stored-checksum comparison only for a save converted
  from the other mode (Q47.16 vs IEEE hashing).
- `engine/sim/PersistentEcs.h`: nested component archives inherit the enclosing save's mode.
- Test: `save_numeric_mode_header` in tests/tests.cpp.
- Evidence: docs/evidence/numeric-mode-stage2b-unit-tests.json (deterministic build: numeric_mode, numeric_mode_float,
  aiverse_tests 279661 checks, 0 failed). Lockstep L2 already merged in (main 0b1e94b5).
- 4.0.0 scope (owner decision) is complete with this stage: core scalar and build option, save/hash codecs and the
  save mode tag; Replay v2 and match compatibility are in the lockstep module. NOT RUN: Mac quick gate, float build
  of the whole engine (4.1.0, roadmap ecs/fixed-point-float-engine).
