# Motion Director — stage G2 handoff (2026-12-12)

Branch `claude/project-thread-jxw6nw`, code commit 8c0bed3c, tested on the tree merged with main at b96207c135:
`docs/evidence/motion-director-g2-merged-linux.json`. Flag `AIVERSE_MOTION_DIRECTOR` still gates nothing new: G2 is
header-only library code plus a test, so main behaviour is unchanged.

## What landed
- `engine/animation/director/MotionProvider.h` — the extension point for a future learned model:
  `ProviderInfo`/`ProviderCapabilities` (prompts, root path, key poses, effectors, reference clips, deterministic,
  remote), `MotionRequest` (sequence, target skeleton, humanoid roles, clip lookup), `MotionProgress` (progress +
  cancellation), `MotionResult` (clip, notifies, per-constraint `ConstraintReport`, max errors, diagnostics),
  thread-safe `MotionProviderRegistry`, `generateMotion` (validates, then dispatches by `sequence.provider`).
- `engine/animation/director/StubMotionProvider.h` — `director.stub`: reference clips (speed-matched to the path via
  `AnimClip::rootSpeed` or `providerParams.referenceSpeed`), eased key-pose blending with holds and clip-sampled key
  poses, root along the path with facing, pelvis translation targets, limb targets via `render::solveTwoBoneIK` keeping
  the current bend plane, end rotations, root-space targets, contact holds; writes Linear T/R/S channels only for nodes
  that move. Deterministic.
- Test `animation_motion_director_stub` on the shared procedural humanoid.

## Tests run (Linux container, Release, GCC)
`aiverse_motion_director_stub_tests` OK: registry, walk along an L-shaped path with the in-place walk clip (root error
< 1e-4 m, facing, legs animate, deterministic), hand reach + end rotation, root-space planted foot held while the pelvis
drops 0.15 m, head key poses met and blended, unreachable target reported as missed, unknown bone / clip / provider,
invalid sequence, cancellation. `aiverse_motion_director_core_tests` OK. Numeric and genre guards OK.
Mac / Windows / Android: NOT RUN (header-only CPU code).

## Readiness

| Subsystem | Status | Remaining |
|---|---|---|
| Curve kernels, root path, sequence document | implemented in source, tested | — |
| MotionProvider interface, registry | implemented in source, tested | out-of-process/remote adapter (G7) |
| Stub provider | implemented in source, tested on the procedural humanoid | FullBodyIK option, look-at for heads, foot-contact auto-detection from clips |
| Retarget/bake, editor ops, MCP, skill | not implemented | G3 |
| Studio sequencer panel, gizmos | not implemented | G4, G5 |
| GPU twin of the stub frame evaluation | not implemented | G6 |

## Risks
- Two-bone IK keeps the current bend plane; a straight limb in the bind pose falls back to the solver's default axis.
- Translation effectors on the root bone fight the root path when both are set; documented, not blocked.

## Next
G3: retarget the provider output to the project skeleton (`GenericRetarget` / `HumanoidRetarget`), bake into the
authoring model through the `animation_edit` transaction, editor operations and MCP tools `motion_*` behind
`AIVERSE_MOTION_DIRECTOR`, skill `aiverse-motion-director`.

## Fix 2026-12-12: layer violation (engine -> libraries)

CI job "Layer dependencies" failed on main after this stage: `StubMotionProvider.h` included
`aiverselib/animation/HumanoidProfile.h`. The engine no longer depends on libraries/: `MotionRequest` gained an optional
`suggestRoles` callback (bone-name role suggestion), which hosts fill with `lib::animation::suggestHumanoidRoles`
(editor op `motion_generate`, test `animation_motion_director_stub`). Bone paths are resolved locally in `BoneResolver`
with the same "root/hips/spine" spelling as `GenericRetarget` `bonePath`. Evidence (Linux container, flag ON build tree):
`tools/layers/check_layers.py` OK; ctest animation_motion_director_core / _stub / _ops, genre_free_engine,
numeric_mode_debt PASS. Not run: Mac / Windows / Android.
