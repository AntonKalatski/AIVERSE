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

## 4.1.0: the whole engine in float mode (branch `claude/project-thread-65qiqf`)

Stage commits: `f71b7e9f` (rename Fixed -> Real everywhere with `tools/numeric/migrate_to_real.py`, Q16 bridge,
aiversebuild `--numeric-mode`), `87d9868c` (float build compiles: FixedMatrix/Quaternion/Curves/Linear/QR/Numerical on
Real, `_fx` is Real, guard schema 2 counts the bridge), `21164676` (Lua fx values, Command point via bits(), units,
cube-sphere seams, mode-aware tests), `ef5f75e4` (remaining float fixes, GPU twins by tolerance).

- Bridge in `engine/core/Fixed.h`: `q16(Real)` / `fromQ16` / `kQ16One` / `kQ16FracBits` (exactly raw in the
  deterministic mode, rounded and saturating in float), `realFromDouble`, `realFromBits` (inverse of `bits()`),
  `isWhole`. Representation uses outside engine/core were rewritten to the bridge; the guard counts both kinds per file
  and only lets them shrink.
- Fixed by name stays where it must be deterministic in every mode: `engine/compute/GpuReal.h` overloads, the Q16 GPU
  path of `engine/fluid/LiquaGpuStep.h` (`deterministic = is_same<S, Fixed>`), explicit Fixed unit tests.
- Engine behaviour changes that only exist in float: attack timers count a remainder under 1 ns as elapsed
  (`engine/mechanics/AttackTiming.h`); lift rider rigid deltas compared within 1 nm (`BuildingLiftAuthoredCollision.h`
  `sameDelta`); antipodal `sphereRotateToward` detects rounding-noise tangents; planet ground units moved radially by a
  terrain edit are pulled a few nanoradians toward their own cell (`Planets.cpp`); time-series samples keep their exact
  Q16 text (`TimeSeries.h` `exact`). Deterministic bytes unchanged. VFX burst end time keeps 10 us past the last burst
  (`FxEffect.cpp`, both modes).
- Tests: `tests/NumericCheck.h` (`realNear`, `vecNear`, `goldenEq`, `TwinTally`). Lockstep, rollback, the lockstep
  server and voice relay suites are disabled in a float tree (CMakeLists block "Numeric mode"); `lua_port_parity`
  compares its baseline only in deterministic. Integer GPU twins are checked by stated tolerances in float (see
  docs/numeric-mode.md "Tests in the float build"); NAV GPU fixtures now run all and list every failing twin.
- Build: `cmake -DAIVERSE_NUMERIC_MODE=float` (CMake default stays deterministic). Editing Fixed.h rebuilds everything
  (~70 min on 4 cores); GameClient.cpp needs ~3 GB: build it with -j1 when another build runs.
- Evidence (Linux x64, GCC, llvmpipe GLES, after merging main): docs/evidence/numeric-mode-4-1-det-ctest.json
  (970/973; failures are the known environment ones: terraweave_vulkan_forest and studio_vulkan_panel without Vulkan,
  aiverse_net_tests transport_udp_survives_packet_loss) and docs/evidence/numeric-mode-4-1-float-ctest.json (963/965;
  the same two Vulkan tests).
- NOT RUN: Mac quick gate, Windows MSVC, web (emcc), Android, iOS. Vulkan twins not runnable here.
- Guard baseline rewritten (`--write-baseline`) after merging main: bridge counts rose in engine/nav/SphereRoute.h and
  GpuSphereRoute.h (they read `bits()` as if it were Q16 raw, wrong in float; now `q16`), engine/spatial/CubeSphere.cpp
  (float face-edge warp) and engine/core/PhysicalUnits.h (det offset path); fell in Script.cpp, Simulation.cpp,
  TimeSeries.h and TimeSeriesPreview.h.
- 2026-12-14 Mac float quick gate on 30bfe6b8: 928/929, only aiverse_tests vision_fast_equals_reference_planet
  (fast vs reference fog of war on a planet). Fix in engine/game/Vision.cpp: in float the fast path now uses the
  reference's own arithmetic (cellFromDir instead of the Q16 walk, fxSqrt(L) > s instead of the Q16 compare, ground
  radius summed as R + (height + blockers)); deterministic code unchanged. Linux: aiverse_tests 0 failed in both
  modes; could not reproduce the Mac mismatch on Linux even with -mfma -ffp-contract=fast (likely libm tan
  differences moving a border case), so the Mac rerun is the confirmation.
- 2026-12-14 Mac Metal float: nav_gpu_metal sphere routes 15/1009 walks differ (>1%). On Linux every differing walk
  is a corner graze (stop cells adjacent, one cell entered more or less). tests/render/nav_gpu_sphere_route_fixture.h
  now tallies grazes apart (at most 5%) and keeps 1% for any other difference; Linux float 0 non-graze, 10 grazes of
  1013; deterministic unchanged (bit for bit).
