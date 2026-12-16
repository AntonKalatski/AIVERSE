# SHATTER D9 handoff — demo, frames, devlog entry (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commit `638faf18360101d932cb5f4b018f64e222ef94f6` (code + media + entry).
Main frozen until v4.1.0; D5+ stays on the branch. Area contract: `docs/agents/destruction.md`.

## What landed on the branch

- `examples/destruction/wall_demo.cpp`, target `aiverse_shatter_wall_demo` (tools + desktop builds, links
  `aiverse_engine` and `aiverse_headless_model_frame`): a brick gate (two pillars, two-course lintel, running bond)
  built as an `Asset` with `runtimeFracture`; two blasts at the foot of the right pillar; the lintel joint overloads
  and the span falls as one debris body. Frames: CPU capture backend, fixed framing, `OUT_DIR [frames] [w] [h]`.
  The run fails if nothing fell (ctest `destruction_demo`, 40 frames at 160x90).
- Media: `docs/devlog/media/2026-12-14-shatter-destruction/gate-collapse.{mp4,jpg}` (90 frames, 30 fps, 960x540).
- Devlog entry `docs/devlog/entries/2026-12-14-shatter-destruction.json` (status in-progress, empty `commit`).
  `tools/site/build.py feed` was NOT run on the branch: run it when landing (fill `commit` with the main SHA).

## Evidence (real runs, Linux, commit 638faf18)

- `docs/evidence/shatter-destruction-d9-tests-2026-12-14.json`: core, split and net tests, the demo twice with the same
  checksum (deterministic build) — exit 0.

## Not run / known

- Debris in deterministic mode moves without rotation and bodies do not collide with each other (visible in the
  video: the span drops straight). Float/Box3D tumbling not captured. Metal, Windows, Mac quick gate, float build.

## Next

D6 (interior faces/UVs on engine/geometry/fracture) after PR #565 merges. At the v4.1.0 unfreeze: merge main, feed,
check, squash D5-D9 into main, Site publish, Mac quick gate; roadmap item stays in-progress until D6.
