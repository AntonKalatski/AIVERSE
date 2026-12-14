# SHATTER: fracture at the hit point, collapse debris, first-person building demo (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commits `08ca277a5` (fracture at the hit point) and `d30a7aad3`
(building demo, collapse debris settings, explicit-camera capture). Main is frozen until the v4.1.0 tag; this lands
with D5..D6 after the unfreeze.

## Why
User feedback on demo v2: the intact gate showed its pre-cut seams; fracture must be computed at runtime where the
hit lands; the demo should be a tall generated building with a car below, shot from first person.

## What changed
- `engine/destruction/Destruction.h`: `SplitImpact`; `runtimeSplitInput` / `runtimeSplit` take the impact; `applyStage`
  gives each broken chunk the first area blast that reaches it; `SplitRecord` saves `focus` / `focusRadius`.
  `DebrisSettings` gained `brittle`, `scatter`, `tumble`, `topple` (saved; validated); `debrisSpawnScatter`;
  `debrisSpawnSpin` takes the tumble scale; `debrisParams` fills `DebrisParams::shape`.
- `engine/destruction/Shards.h`: `splitSitesWorld` uses the saved focus.
- `engine/destruction/Debris.h`: `DebrisParams::shape` (48 bytes now), `debrisTopple`; integrate (ground) and apply
  (supported by a box) topple before they may rest. `GpuDestructionDebris.h`: `dTopple`, same expressions, Params
  struct with `shape` on Metal and GLSL.
- `engine/render/HeadlessModelFrame.{h,cpp}`: `renderHeadlessModelFrame(model, backend, w, h, const Camera&)`.
- `examples/destruction/building_demo.cpp`, CMake target `aiverse_shatter_building_demo`, ctest
  `destruction_building_demo` (330 ticks, no drawing; fails without a collapse and a broken car).
- Tests: `destruction_split` `focused()`; `destruction_debris` `collapse()` (brittle, scatter, save of the settings,
  topple of a standing plate vs. resting on its edge without topple, out-of-range params); GPU fixture runs topple on
  every multi-body run and checks toppling changed the outcome.
- Docs: `docs/agents/destruction.md` (three entries), devlog entry media
  `docs/devlog/media/2026-12-14-shatter-destruction/tower-collapse-first-person.{mp4,jpg}` (feed not run yet; commit
  field empty until landing).

## Evidence (Linux x86_64, this branch)
- `docs/evidence/shatter-destruction-building-tests-2026-12-14.json`: core, debris, split, shards, net, adapters, load
  tests pass; the demo run twice for 450 ticks gives the same line (checksum 3816584869583492865, collapse at tick 114,
  969 fallen pieces, 5 car chunks broken).
- `docs/evidence/shatter-destruction-building-gpu-vulkan-2026-12-14.json` (lavapipe) and `...-gpu-gles-...` (llvmpipe,
  `EGL_PLATFORM=surfaceless`): SHATTER twins bit-exact including toppling.
- `ctest -R ^destruction`: 11/11. Numeric guard ok; twin catalog ok (183 algorithms).
- Not run: Metal, Windows, Mac quick gate, float build of the demo.

## Limits and next steps
- Shooting, aim script and the "falling body crushes what it lands on" rule are demo logic. Candidates for the engine:
  impact damage from debris bodies, and splitting a flying body on impact (needs pieces born at the body pose).
- Debris settings have no MCP / asset field yet (native API only); add a `debris` block to the asset or a settings op.
- Box contacts remain; toppling replaces torque only for supported bodies.
- Landing: merge main, `python3 tools/site/build.py feed`, check, squash with D5..D6, Site, Mac quick gate.
