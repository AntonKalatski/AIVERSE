# Museum hall 6 shooting range — handoff 2026-11-29

Branch `museum/range` (worktree `/home/claude/wt-range`), based on `feature/material-showcase-20261129`;
merged `museum/geometry` 7a73ba8ec (room hook) and `feature/material-showcase-20261129` 821c498c5
(walk bar, light switches, streaming). Owner request: "И ещё одну комнату с анимацией и стрельбище"
+ clarifications (real weapon on a stand, E to take it, first-person arms with reload, reactive
targets, credits). Scope change during the work: hall 6's animated characters moved to the VIVID
agent (`museum/vivid`); this branch keeps the range only (see "Animation pieces" below).

## What was reused (engine owners, no competing solver)

- Hitscan: `engine/mechanics/EcsHitscanResolutionSystems.h` (`addHitscanResolutionSystem`,
  `resolveHitscanIntent`, `selectClosestHitscanCandidate`) — the range registers it unchanged.
- Ammo / reload / cadence: `WeaponStateComponent`, `WeaponReloadComponent`, `stepWeaponReload`,
  `WeaponParametersComponent::fireInterval`, `commitAcceptedShot` (EcsTimedMechanics /
  EcsWeaponLaunchSystems).
- `Simulation` / ECS `World` (60 Hz fixed tick, checksum), Fixed-point math, `world::Bounds`.
- Obstruction: the walk collision `physics::Scene::raycast` (Box3D) of `WalkHost`.
- First-person arms: `render::loadModel` (GLB, skinning, KHR spec-gloss approximation),
  `render::Animator` (idle / walk blend / fire / reload, crossfades, `finished`).
- VFX: SpectraFX `fx::ParticleSystem` (`parseEffect`, builtin textures, `renderScene` into the open
  scene pass before `resolvePrisma`).
- Audio: `audio::AudioEngine` with a procedural `synth` bank (no sound files), positional voices.
- Streaming: the recipe `streaming` cells (`BenchStreaming`, `SceneStreamingCells`).

## New shared engine code (with tests)

- `engine/mechanics/EcsReactiveTargets.h` — library `ecs-reactive-targets`
  (`AIVERSE::lib_ecs_reactive_targets`, catalog entry, skill `aiverse-ecs-reactive-targets`):
  hinged plates that knock down (upper face), spin on the post (outer edge) or wobble (low face),
  ring score, timed reset (Down -> Rising -> Ready), station-held tool (pick up within reach inside a
  zone, put back with the same key, auto-return when leaving the zone), trigger gate (no shot
  without the tool / outside the zone / while reloading / before the cadence, dry-fire event),
  per-tick `ReactiveRangeSession::events`, deterministic `reactiveShotSpread`.
  Not genre code: any project can build a range, a carnival stall or switch puzzles with it.
- `engine/render/ImpactMarks.h` — bounded ring of oriented surface marks in a parent frame (moving
  plates keep their holes), `markMatrix`.
- `engine/render/ProceduralMesh.h` — boxes, ellipsoids, frusta, discs written into a `render::Model`
  node (plates with painted rings, 7-segment digits, crosshair, marks).

## Range host and content

- `apps/renderbench/WalkRange.h` (+ `WalkHall.h` hall space S = (x = -v, y, z = u), `WalkRangeContent.h`
  effects and sound bank). Hooks in `Bench.h` only (`#ifdef AIVERSE_BENCH_RANGE`): `walkEvent` gives
  the range priority for **E** while the pistol is held or when standing at the counter looking at
  the stand (otherwise E/click go to the light switches), **left click** and **R** while holding;
  `range.update` after the walk camera; `range.draw` with the scene; `range.drawEffects` between
  `render` and `resolvePrisma`; `range.stream` after streaming; report key `range`; shutdown.
  `WalkHost.h` is unchanged.
- Held weapon: `fps_pistol_animations.glb` (arms + XD pistol). Measured with the new probe
  (`aiverse_museum_range_assets`, engine importer): metres; the rig looks along model +Z from
  `Head_Cam_014` (0, 0.216, 0) → view offset (0, -0.216, 0), rotation Y 180°; muzzle point
  (-0.045, 0.108, 0.52) on slide bone `Rif_059` at idle t = 0; 81 joints, arms palette 50.
  Clips: Idle 1.98 s, Walk 0.65 s, Fire 0.23 s, Reload_easy 1.32 s, Reload_full 1.65 s.
  On the counter the same rig is drawn with arm bones collapsed (pistol alone, on its side,
  muzzle downrange). 10-round magazine, 60 reserve, 0.16 s cadence, 1.65 s reload.
- Display: `t77_handgun.glb` (on its side, muzzle downrange), `akm.glb` (copy `.002`, already lying
  flat; the `.001` copy hidden), across the counter.
- Targets: 6 plates at 20 m (3), 28 m (2), 36 m (1); reset 3 s. Holes on plates (move with them)
  and on walls/backstop; sparks on hits, dust on misses; ting / thud / shot / dry / pickup / reload
  sounds; recoil kick with partial recovery; crosshair + hit marker (red on knock-down);
  7-segment scoreboard (score, hits, shots, rounds).
- `tools/renderbench/museum_rooms/range.py`: target posts/feet/hinges, rubber mats, key plaque
  ("E — взять / положить оружие · ЛКМ — выстрел · R — перезарядка"), scoreboard frame, credits sign
  (all three CC BY 4.0 credits), one point light over the targets (scene total 31 of 32), data in
  `scene.json museum.halls[range].data.range`.
- `museum_showcase.py`: hall 6 detail objects go to `detail_range.gltf` with streaming cell
  `hall-range`; the weapon GLBs (~240 MB) import on a worker when that cell is wanted and upload on
  the owner thread (`WalkRange::stream`); they stay resident afterwards (no unload).
- Assets: not in the repository. On the Mac: `demos/museum/assets-incoming/` (gitignored), scene
  paths `../assets-incoming/<file>`. Package draft + attribution:
  `demos/museum/packages/museum-range-weapons/` (AIVERSE-PACKAGES, not published). A missing file
  disables that weapon only (stderr + report `range.errors`).

## Animation pieces (kept as shared engine code, not wired into the museum)

- `engine/render/ProceduralHumanoid.h`: the MotionWeave humanoid fixture promoted from
  `tests/animation/HumanoidLocomotionFixture.h` (now a forwarder) + `addMannequinMeshes`.
- `engine/animation/LocomotionPresentation.h`: `RootMotionRoute` (graph states driven by a script,
  host moved by `extractClipRootDelta`) and `adaptLegsToGround` (two-bone foot IK on steps with
  pelvis drop). Available to the VIVID agent for walking/turning characters.

## Commits

- 082d17fed stage 1 (library, marks, host, room content, probe, package draft)
- 8849620a3 measured weapon placement, material fixes, content test
- f0ec1cf29 merge of feature/material-showcase-20261129, walkEvent input, streaming cell
- (this handoff commit; see `git log`)

## Tests really run (Linux x86-64, GCC 13, Release, `/home/claude/build-range`, sources at f0ec1cf29 + this doc)

`ctest -R "ecs_reactive_targets_test|motionweave_locomotion_presentation|motionweave_core|motionweave_walk_generator|impact_marks|museum_range_content|museum_range_assets"`
with `AIVERSE_MUSEUM_RANGE_ASSETS=<assets-incoming>`: **7/7 passed** —
- `ecs_reactive_targets_test`: no fire without the tool, pickup reach and zone, put back,
  knock-down + score 7, down plate not hittable, reload, reset to Ready and hittable (score 10),
  spin and wobble settle, host obstruction blocks, cadence, dry fire, auto-return, no reload/pickup
  outside the zone, replay checksum identical, spread deterministic.
- `motionweave_locomotion_presentation`: mannequin mesh validity and height; square route closes
  (end (0.000, 0.020) m, 1.000 turn, walk/stop/idle/turn order); foot IK +12 cm step and -10 cm drop.
- `motionweave_core` (292 checks), `motionweave_walk_generator` (forwarded fixture still works).
- `impact_marks`, `museum_range_content` (effects parse with `fx::parseEffect`, bank loads offline,
  6 sounds), `museum_range_assets` (the three real GLBs load with the engine importer).
- `python3 tools/renderbench/museum_showcase.py /tmp/museum-out --no-strata` completes: 31 point
  lights, cells materials/light/gi/glass/range.
- `CMakeFiles/aiverse_renderbench.dir/apps/renderbench/main.cpp.o` compiles with the real flags
  (`AIVERSE_BENCH_WALK=1`, `AIVERSE_BENCH_RANGE=1`).

NOT RUN: the full `aiverse_renderbench` link on Linux (413 steps on a shared 2-core host; started,
not finished at hand-off), any renderbench run (no display here), Metal, the merged-tree Mac quick
gate, `check_feature.py --ready` (manifest is partial: MCP/Studio not implemented).

## Known gaps / risks

- Spec-gloss materials of the FPS GLB import as factor approximations (roughness 0); the data sets
  roughness/metallic per material. Engine importer gap: convert spec-gloss textures to metal-rough.
- Plates are not in the walk collision; visitors can walk into the lane (the counter blocks most).
- Spinning plates are hittable only while within 0.35 rad of square (AABB in the range frame).
- Weapons never unload once streamed in. AKM 4k from the author's HQ pack: documented only
  (packages README), not built.
- Reload sim time is 1.65 s for both clips; the partial clip (1.32 s) then idles briefly.

## What the coordinator must check on Mac

1. Build `aiverse_renderbench` (BUILD_VOLUME tree), copy the three GLBs to `demos/museum/assets-incoming/`,
   run walk mode; stderr should print `range: 3 weapon(s) resident` when approaching hall 6.
2. Viewmodel framing: arms/pistol visible lower right, not clipped by the near plane (0.05 m), FOV
   looks right; adjust `view.offset` / `rotationDegrees` in range.py if not. Check skinning (arms
   rig is reported imperfect) and that idle/walk/fire/reload play; muzzle flash at the barrel.
3. Weapons on the counter: pistol (arms hidden) and T77 lying on their sides on the mats, muzzles
   downrange; AKM across the right mat; no floating/intersecting. Material look of the XD/arms.
4. E at the counter picks up / puts back; walking away returns it; E elsewhere still toggles light
   switches; clicks outside the range do not fire.
5. Targets: upper hits knock down and rise after 3 s, edge hits spin, low hits wobble; holes stay
   on plates and backstop; sparks/dust; hit marker; scoreboard digits readable and not mirrored
   (also the key plaque and credits sign).
6. Sounds play (device) and are not too loud; recoil feels modest.
7. Merged-tree Mac quick gate before main.

## 2026-11-30 — weapons missing in walk mode («Оружия нет»), branch museum/range-weapons

Root cause: `WalkRange::stream` (since f0ec1cf29, weapons stream with cell `hall-range`) imports the
GLBs on a worker *after* `Bench::init`. `Bench::init` sets `platform::setHostedView(&content)` (content
root = scene folder) and clears it at its end, so the worker's `platform::readContentFile` resolved
`../assets-incoming/<file>` (Mac) / `weapons/<file>` (Windows package) against the app's own content
root (`<exe>/content` or `content`) and then the CWD: every weapon was "unavailable", only the mats
(static `detail_range.gltf`) showed. The same happens with streaming off (`stream(d, true)` is also
called from `draw`). Windows package: affected the same way (launcher CWD = package root, files in
`scene\weapons`). Before f0ec1cf29 the import ran inside init and resolved correctly.

Fix (6e1d4992c):
- `apps/renderbench/WalkRange.h`: `initialize(d, config, sceneRoot)`; the worker import reads with
  `BenchStreaming::reader(sceneRoot)` (the worker-safe reader all other streamed content uses);
  the error names the folder. `apps/renderbench/Bench.h` passes `content.contentRoot`.
- `demos/museum/run.command`: finds the three GLBs (`$AIVERSE_MUSEUM_WEAPONS_SOURCE`, this checkout's
  `assets-incoming`, any git worktree's, the BUILD_VOLUME copy), keeps a copy in
  `$OUT/weapons` (BUILD_VOLUME), links them into `scene/weapons`, exports `AIVERSE_MUSEUM_WEAPONS=weapons`
  (same layout as the Windows package) and regenerates a scene still naming `../assets-incoming`.
- `tools/renderbench/museum_rooms/range.py`: comment only.

Evidence: single-TU `g++ -fsyntax-only` of `apps/renderbench/main.cpp` with `AIVERSE_BENCH_RANGE=1`
(no WALK: Box3D headers) passes; `bash -n demos/museum/run.command` passes. Windows CI and the Mac
walk run: see the report / next entries. NOT RUN yet: Mac build and walk (Mac not connected).

Windows CI run 46380019477 (branch museum/windows-range at 6e1d4992c): success; MSVC build with
`AIVERSE_BENCH_WALK/RANGE/VIVID/WITH_VULKAN`, museum-weapons.zip SHA-256 ok, `weapons 3/3` in
`out/scene/weapons`, scene.json names `weapons/<file>.glb`, package `scene/weapons` 226.8 MB, smoke exit 1
as expected. No GPU there: the walk itself (weapon import at runtime) is not exercised by CI.
Generator check (Linux, stand-in files, `AIVERSE_MUSEUM_WEAPONS=weapons ... --no-strata`): scene.json
names `weapons/akm.glb`, `weapons/fps_pistol_animations.glb`, `weapons/t77_handgun.glb`.

Next: Mac queue job (prepared as `range-weapons-1.job`: build, fresh scene with weapons linked into
scene/weapons, walk start behind the counter, capture) — expect
`range: 3 weapon(s) resident` and a capture of the counter.
