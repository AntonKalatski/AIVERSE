# Motion Director — stages G0/G1 handoff (2026-12-12)

Branch `claude/project-thread-jxw6nw`, code commit `236e398e7053646e15f66b1c2c9ee43d68fdea81`.
Target release 4.1.0. Lands in main behind CMake option `AIVERSE_MOTION_DIRECTOR` (default OFF): the option gates the
editor operations, MCP tools and Studio panel that later stages add. G0/G1 add only header-only code plus one test, so
behaviour with the option OFF is unchanged.

## What landed
- `engine/core/CurveKernels.h` — scalar-generic Hermite, Hermite derivative, Catmull-Rom (+derivative), uniform
  B-spline and arc-parameter kernels. `engine/core/FixedCurves.h` now delegates to them and keeps only its Q47.16
  overflow guards. Fixed results are bit-identical: the test pins a hash recorded from the previous inline formulas.
- `engine/animation/director/MotionPath.h` — float root path (linear or Catmull-Rom, open or closed, ≤1024 points),
  arc-length table (16 samples per segment), position/tangent by distance. `GPU-TWIN: exempt` (editor authoring).
- `engine/animation/director/MotionSequence.h` — `*.motion.json` document v1: root path + timing keys (time → distance)
  + facing (path / fixed / look-at), effector target tracks (bone path or humanoid role, world/root space, position,
  optional rotation, weight, contact hold, fade), key poses (bones or source clip sample, hold), prompt segments,
  reference clips, notifies, provider id + params. `sampleRoot`, `sampleEffector`, `keyPoseBlendAt`, `promptsAt`,
  `validate` (diagnostics with JSON paths), `parseSequence`, `toJson`.
- Test `animation_motion_director_core` (always built with `AIVERSE_BUILD_TESTS`).
- Manifest `docs/features/motion-director.json`, feature policy entry, MotionWeave roadmap item `motion-director`,
  owner rules and GPU-twin table in `docs/agents/motionweave.md`.

## Tests run (Linux container, Release, GCC)
`docs/evidence/motion-director-g1-linux.json` at the code commit, repeated on the tree merged with main (`docs/evidence/motion-director-g1-merged-linux.json`, branch commit 2ac9481d):
`$BUILD_ROOT/aiverse_motion_director_core_tests` OK; `check_numeric_mode.py` ok; `check_engine_genre_free.py` ok;
`check_contracts.py` 0 errors. Also passed via CTest: `motionweave_genre_boundary`, `genre_registry`, `skill_catalog`,
`skill_routing`, `skill_audit`. Mac / Windows / Android: NOT RUN (header-only, no platform code).

## Readiness

| Subsystem | Status | Remaining |
|---|---|---|
| Curve kernels shared with fixed point | implemented in source, tested | — |
| Root path, arc length | implemented in source, tested | centripetal option if authors need it |
| Sequence document, sampling, validation, JSON | implemented in source, tested | schema doc for users (G7) |
| MotionProvider interface + stub | not implemented | G2 |
| Retarget/bake, editor ops, MCP, skill | not implemented | G3 |
| Studio sequencer panel, gizmos | not implemented | G4, G5 |
| GPU twin of batched frame evaluation | not implemented | G6 |

## Risks
- Effector `bone` uses hierarchy paths like `GenericRetarget::bonePath`; role resolution through `HumanoidProfile` lands
  with the stub provider.

## Next
G2: `MotionProvider` interface (async request with progress/cancel, capability flags), provider registry and the
`director.stub` provider (root follows the path, key poses interpolated, reference clip as base, targets and contacts
through `AnimationRig`/`FullBodyIK`), tested on a procedural humanoid.
