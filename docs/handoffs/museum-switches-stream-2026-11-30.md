# Museum light switches over streamed halls — handoff 2026-11-30

Branch `museum/switches-stream` (worktree `/home/claude/wt-switches`), from `origin/museum/windows-assets`
ffbbe8d99. Build tree `/home/claude/build-switches` (Linux, Release, Ninja, physics + autoLOD on).

| Commit | What |
|---|---|
| 9092f1691 | Stage: switch bindings follow streamed models; generator names the streamed model |

## Bug

Owner's Windows/Vulkan walk (`/tmp/win-walk-2.txt`): every switch logged
`walk: switch <room>: emissive detail.gltf <node> not found` (NeonCube, range_Sign_vivid,
corridor_GuideStrip, lod_gallery_* …). Since content streaming each hall's detail lives in a
streamed model `detail-<hall>` (`detail_<hall>.gltf`), published after start and released / re-published
later, but `Bench::initSwitches` resolved the references once at start against the resident models only,
and the generator still wrote `"model": "detail.gltf"` for nodes it had moved into the hall files. The
switch toggled lights but the hall's LEDs/neon/signs never dimmed; the corridor rocker (in
`detail_materials.gltf`) never flipped.

## Changes

- `apps/renderbench/WalkSwitchBindings.h` (new, CPU only): binds switch emissive references
  (per-switch material copies of a node's materials, or a material name) and rockers to a model;
  `bind()` on start for resident models and on publish for streamed ones (applies the switches' current
  levels, so a hall re-published while its switch is off comes back dark), `unbind()` on release,
  `apply()` pushes levels. Warnings only for truly missing references: a reference naming a model is
  reported when that model is bound without the node; a reference naming no known model at `finish()`;
  model-less references and explicit rockers once every declared streamed model has been bound once.
- `apps/renderbench/BenchStreaming.h`: `onModelPublished` (after upload, before the first draw) and
  `onModelRetired` (release, and a failed publish) hooks; `Content::path` and `Content::nodeWorld`
  (per-node override, drawn via `drawModelInstances`). `ModelInstances.h`: optional `nodeWorld`.
- `apps/renderbench/Bench.h`: `initSwitches` uses the bindings and the hooks; the old
  `SwitchMaterial/SwitchRocker` lists are gone. Static grid / dynamic light / dynamic GI toggling is
  unchanged (`applySwitches`). Autopilot walks now bind switches too (not toggled, levels stay on), so
  the autopilot log shows unresolved references.
- `tools/renderbench/museum_showcase.py`: `split_detail_by_hall` returns node -> `detail-<hall>`; switch
  emissive references to moved nodes name that model id.
- `tests/render/WalkControls.cpp` (`walk_controls`, now linked with `aiverse_models`): bindings test
  (resident + streamed model, publish after startup, toggle, release, re-publish of a fresh copy keeps
  the off state, rocker flip, missing-node warnings); with a scene argument it loads every referenced
  glTF and asserts every emissive reference and rocker resolves.

## Tests (real, Linux)

See the next section for the renderbench run; numbers below are from this tree.

- `aiverse_walk_controls_test` — PASS (time of day, switches, bindings).
- `aiverse_walk_controls_test /home/claude/switches-run/scene/scene.json` (freshly generated museum):
  `8 switches, 22/22 light references resolved, 0 warnings`;
  `scene switch bindings: 26 material refs, 8 rockers, 0 unresolved emissive, 0 warnings` — PASS.
- Same test on a copy of that scene with the old `"model": "detail.gltf"` references: reproduces the
  owner's `emissive detail.gltf NeonCube not found`, `… Bulb not found` (the check catches the bug).

## Mac run (build queue job `switches-1`, Metal, branch HEAD 8aba77608)

`$BUILD_VOLUME/aiverse-buildq/done/switches-1.log`, build `$BUILD_VOLUME/AIVERSE-builds/buildq/switches`
(targets `aiverse_renderbench aiverse_walk_controls_test`, build exit 0 in 158 s). Post step: fresh museum
generated into `buildq/switches-run/scene` (MetaHumans/mocap from material-showcase; no STRATA cook or
TerraWeave export copied), then:

- `aiverse_walk_controls_test scene.json` — all sections PASS; `8 switches, 22/22 light references
  resolved, 0 warnings`; `scene switch bindings: 26 material refs, 8 rockers, 0 unresolved emissive, 0 warnings`.
- `AIVERSE_WALK_AUTOPILOT=1 aiverse_renderbench --walk --profile full --warmup 30 --samples 30` — exit 0.
  Cells corridor, gi, glass, light, materials, range, strata published (strata uncooked: 447 s publish),
  then glass/strata/range/corridor released. **No `walk: switch … not found` line**; the only 4
  "not found" lines are the range weapon .glb files absent from this scene (unrelated). Report:
  `walkSwitches 8, walkSwitchMaterialCopies 26, walkSwitchGridRecords 41663`. `autopilotDone` false
  (the run ends after its samples, not at the end of the route).

Not run: Windows/Vulkan (owner's machine), manual toggling in a live walk on the Mac, a re-publish
of a cell inside the renderbench run (covered by the `walk_controls` bindings test only).

## Next

Owner re-runs the Windows walk with this branch: expect no `emissive … not found`; toggle a hall switch,
walk out until the hall is released and back in — its LEDs/neon must stay in the switch's state.
