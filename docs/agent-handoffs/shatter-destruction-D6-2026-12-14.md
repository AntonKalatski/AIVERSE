# SHATTER D6 + debris contacts handoff — irregular shards instead of boxes (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commits `854da5e36` (debris rotation, contacts, ghosts; CPU + GPU twin)
and `139d9ebdc` (Shards.h, demo v2, docs, media). Main frozen until v4.1.0. Area contract: `docs/agents/destruction.md`.
Why: the user saw the D9 demo and asked why the debris were cubes instead of shards, given that Modeling has a
fracture cut.

## What landed on the branch

- `engine/destruction/Debris.h`: three-phase deterministic tick `debrisTickReference` (integrate with Q14 quaternion
  spin and rotated extents; Jacobi contacts against bodies and standing chunk boxes; apply with rest on support).
  `DebrisSpin`, `DebrisStatic`, `DebrisContact`, ghost flag 4 for bodies born inside another box. `debrisStep` keeps
  the D4 behaviour (identity rotation).
- `engine/destruction/GpuDestructionDebris.h`: three kernels (masks 3, 15, 11), a dummy static buffer when there are
  none (GLES refuses aliased bindings). `step(d, bodies, spins, statics, contacts, params, ticks)`.
- `engine/destruction/Destruction.h`: `DebrisBody::spin` (saved), spawn spin from the event key, none when born
  supported, ghost when born inside a box, `chunkBox`/`debrisBox` follow the rotation, `debrisTransform`.
- `engine/destruction/Shards.h` (D6, presentation, catalog `destruction.shards` Exempt): `voronoiShards`,
  `splitSitesWorld`, `ShardShapes`, `shapeFromMesh`, `markCutFaces`, `shardMesh`, `chunkPose`, `shapeVolume`.
- `examples/destruction/gate_demo.cpp` (target `aiverse_shatter_gate_demo`, replaces `wall_demo.cpp`; CMake block at
  the end of CMakeLists.txt because it needs `aiverse_modeling`): stone gate cut by `fractureDocument`, two blasts,
  frames with exact shapes and poses. ctest `destruction_demo` runs it without frames.
- Tests: `tests/destruction_debris_test.cpp` (rotation, isqrt, extents, stacking, side contact, ghost, pair push),
  `tests/destruction_shards_test.cpp` (ctest `destruction_shards`), GPU fixture with spins, statics and ghosts.
- Devlog entry and media updated (`stone-gate-collapse.{mp4,jpg}`); feed still not run (run when landing).

## Evidence (real runs, Linux, commit 139d9ebdc)

- `docs/evidence/shatter-destruction-d6-tests-2026-12-14.json`: CPU tests and the demo twice with the same checksum.
- `docs/evidence/shatter-destruction-d6-gpu-vulkan-2026-12-14.json` (lavapipe) and `...-gpu-gles-...` (llvmpipe,
  EGL_PLATFORM=surfaceless): twins bit for bit, including the new debris tick.

## Not run / known

- Metal, Windows, Mac quick gate, float build. Contacts are box against box: irregular pieces overlap a little; no
  torque from impacts; settled debris never wakes. The D3 tree load model is sensitive to where shards appear.
- Save compatibility: `DebrisBody` io gained `spin` (saves with debris bodies from earlier builds will not load).

## Next

Land D5-D9 + D6 squashed into main after the v4.1.0 unfreeze (feed, check, Site); Mac quick gate. PR #565 is no
longer needed for D6; its mesh slicer may replace the clipper later behind the same interface.
