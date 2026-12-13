# Handoff: museum MetaHumans through Studio's package step (branch `museum/mh-full`)

Feature manifest: `docs/features/museum-mh-full.json`. Area rules: `docs/agents/motionweave.md` (VIVID),
canonical contract `docs/vivid.md`. Never merge into `main` from this branch; MAIN integrator squashes.

## State inherited (commits up to `a4c137d30`, previous agent)

- Card textures with alpha=255 (rectangles): the package step bakes the companion coverage atlases
  (metahuman-to-glb, pinned SHA in `tools/renderbench/museum_metahuman_maps.json`) into alpha; Bo/Bruce too.
- White mouth: `bake_materials.cjs` attaches T_Teeth_BaseColor/Normal/mouthOcc (teeth colour forced opaque).
- Mac queue jobs `vivid-1` (build + package + close-ups) and `vivid-2` (ctests) were queued; results are in
  `$BUILD_VOLUME/aiverse-buildq/done/` once the Mac is reachable. **Not read by this session.**

## Stage A — 2026-11-30 (Windows PC session): UE read-only export, Bruce jacket fix

Code commit: `110c6deba22456922bfebeb724a8855d32ad7600` (on top of `a4c137d30`; `origin/museum/windows-main`
had nothing new at `5b3e9396b`).

### UE export (project `D:/Projects/editor-game/Project/EditorGame.uproject`, UE 5.7.4, strictly read-only)

Nothing was saved, created, moved or deleted in the project; only assets were loaded and textures exported
with `AssetExportTask` + `TextureExporterPNG` to `D:/AIVERSE-exports`. The editor had pre-existing dirty
packages that are NOT ours (`/Game/SM_MERGED_StaticMeshActor_52`, maps `ResidentialHouses`,
`Swimming_Pool`); they were left untouched and unsaved.

- **Bruce's outfit found.** The companion `bruce.glb` materials `MID_M_techwear_bodyShapeG_MH_Jacket_66`,
  `MID_M_Tecwear_MH_Pants_67`, `MID_M_Tecwear_MH_Shoes_68` come from the Fab outfit
  `/Game/Fab/MetaHuman_Techwear_Outfit` (MICs `M_techwear_bodyShapeG_MH_Jacket`, `M_Tecwear_MH_Pants`,
  `M_Tecwear_MH_Shoes`, master `.../Common/Materials/M_fabric_simpler`). The outfit has **no base-colour
  texture**: colour is procedural (layer colours × masks), so the companion baked a 1024² BaseColor whose
  island padding is smeared — the "spikes".
- Exported to `D:/AIVERSE-exports/bruce-techwear/`: `textures/` (4096² `techwear_bodyShapeG_Jacket_Mask_Map`,
  `..._Jacket_AO_Map`, `techwear_bodyShapeG_Normal`, `techwear_Pants_Mask_Map/Normal`, `techwear_AO_Map`,
  `techwear_Shoes_Mask_Map/AO_Map/Normal`, plus the tiling micro/macro maps), `techwear_materials_ue.json`
  and `M_*_ue.json` (all scalar/vector/texture/static-switch parameters), `mh_materials_outfit.json` (the
  overlay). Reproducible with `tools/renderbench/ue_export_outfit.py` (config `D:/AIVERSE-exports/tools/bruce_outfit.json`).
- Master graph read through `MaterialEditingLibrary` (inputs + output pin names): A =
  lerp(diffuse_color_1, diffuse_color_2, **Masks.G**); B = B_diffuse_color_1 by **Masks.B** (switch
  "MaterialB option"); C = C_color by **AO.A** (switch "DoMaterialC"); AO = AO.R; Masks.R = wear/variation.
- **Strand grooms: NOT exported — blocked.** 177 GroomAssets exist (Ada/Bruce/Taro use plugin wardrobe
  grooms, e.g. `/MetaHumanCharacter/Optional/Grooms/Bindings/Hair/WI_Hair_S_Casual`), but UE 5.7.4 has no
  GroomAsset exporter (exporter list checked: no Alembic/USD groom exporter), Python exposes no strand
  data, the grooms carry no source `.abc` (only `Hair_HA556` names `C:/Users/xuchenke/...HA556.abc`,
  absent), and the MetaHuman Character pipelines present (Default/Legacy/UEFN) assemble INTO the project
  (forbidden) — there is no DCC export pipeline here. Our engine also has no strand import path
  (`HumanGroom` is cards + procedural guides). Options for later: a read-only C++ commandlet reading
  `FHairDescription` (needs a plugin build — touches the project), or Epic's DCC export on a scratch copy of
  the project.

### Code (shared tools, no museum-only hack)

- `tools/vivid-dna-import/bake_materials.cjs` cloth path: optional `params.layers`
  (`[{texture, channel, color}]`, composited over the A blend), `ao_channel`, and
  `calibrate_colors_from_gltf` (each colour = median of the exported glTF colour map over texels the source
  masks give to that colour alone, AO divided out; < max(8, texels/4096) samples keeps the authored colour).
  Existing specs are unaffected (defaults: no layers, AO channel R, no calibration).
- `tools/renderbench/museum_metahumans.py` `merge_outfit()`: `<incoming>/<name>/outfit/mh_materials_outfit.json`
  + `outfit/textures/` replace companion specs with the same `material_name`; maps merged by hard link/copy
  into `<out>/maps/<name>.merged`; a newer overlay triggers a rebake. Same hook in `museum_assets.py`.
- `tools/renderbench/ue_export_outfit.py`: editor-side read-only exporter (refuses an output inside the project).

### Tests actually run (Linux container, node 22.23.5, pinned tooling)

- `node tools/vivid-dna-import/test_bake_materials.cjs /tmp/mhtool /tmp/bt` — PASS (new case: layer stack
  G/B/AO-alpha, calibration ignores padding spikes, missing layer map rejected; old cases unchanged).
- `python3 tools/renderbench/test_museum_outfit_overlay.py` — 2 tests OK.
- End-to-end: `museum_metahumans.py /tmp/brucein /tmp/bruceout --tooling /tmp/mhtool` with the companion
  `bruce.glb` (pinned commit `5faa13fb`) + UE overlay — 11 material steps, 4 groom bindings, 42 s. Jacket
  calibration (linear): dark 0.019, yellow (0.72,0.36,0.02), B (1.0,0.66,0.05), C grey (0.55,0.52,0.51).
  Visual check of the rebuilt 4096² jacket map: island-border spikes gone (residual AO padding streaks only
  outside islands). Images kept local (third-party content), not committed.
- `ue_export_outfit.py` executed in the UE editor: 3 materials, overlay identical to the hand-checked spec.
- **NOT RUN:** the museum render with the new Bruce package (Mac unreachable), C++ build/ctests.

### To reach the museum

Copy `D:/AIVERSE-exports/bruce-techwear/{mh_materials_outfit.json,textures/}` to
`demos/museum/assets-incoming/metahumans/bruce/outfit/` on the Mac (≈ 115 MB; never commit), then
`run.command` rebakes Bruce. Licence: Fab listing "MetaHuman Techwear Outfit" (Fab Standard Licence per
Fab; verify the listing before distribution) — used only to rebuild Bruce's already-exported outfit map.

## Stage B — 2026-11-30: "the walkers walk like robots" (hall 6)

Code commit: `49dac8b8d4fdabde285acf560fc81756e343f2f1` (on top of stage A handoff `5a926ffb9`;
`origin/museum/windows-main` unchanged at `5b3e9396b`).

### Diagnosis (measured, not guessed)

Diagnostics ran the real engine code (`retargetBvhWalkCycle` / `humanMocapWalk` / `sampleClip`, one TU
with `Animation.cpp`) on Bruce's skeleton (1689 nodes from the companion `bruce.glb`) and the CMU BVHs, plus
a C++ re-implementation of the hall's walker schedule (12-point Catmull-Rom ellipse 3.5 × 1.95 m, stops at
0 / 0.5 for 3.5 s, 0.5 s ramps, look-ahead heading). Retarget fidelity itself is fine (stick figures match
the source). Causes, in order of visibility:

1. **Clip choice / tempo.** Walker 1 used `07_01`: subject 7's brisk walk, natural 1.57 m/s on Bruce, arm
   swing 0.65 leg lengths, forearm rise 65° (95th pct) — "pumping" arms — and the path forced 1.30 m/s,
   i.e. the capture played ~17 % slow motion (phase follows distance). Measured 51 CMU takes; relaxed
   everyday walks are subject 35 (`35_0x`, swing ~0.27, rise ~38°) and subject 16 (`16_15`, 0.26 / 38°).
2. **Stance flicker.** Stance weights from a one-frame velocity at 120 Hz flickered (0 / 1 / 0.5 within a
   step), so the baked stance lock split one stance into several plants (re-anchoring → ticking foot).
3. **Skating on turns.** The path's ends have a curvature radius ≈ 1.1 m; a straight-line cycle turned by
   the path heading drags the planted foot sideways: **14.7–15.5 cm/s** planted-ankle slide on curves,
   5.6–5.9 cm/s on straights (pace mismatch).
4. **One gait cycle repeated** (two steps loop) — the same step over and over.

### Fix (shared MotionWeave / VIVID code; museum only picks clips and pace)

- `engine/render/BvhWalkCycle.h`: period-anchored multi-cycle loops (`BvhWalkCycleOptions::cycles`, whole
  cycles ±10 %, too short → `invalid_argument`); windowed (±`stanceWindowSeconds` = 25 ms), gap-joined and
  smoothed stance detection; `BvhWalkCycle::stance/keyTime/cycles` + `bvhWalkStanceAt`; new
  `BvhWalkStanceLock` run-time adapter (holds planted ankles in world space with the existing
  `solveTwoBoneIK`, foot keeps its world orientation, correction capped at `maxOffset` = 6 cm, then the
  anchor follows).
- `engine/character/vivid/HumanWalkPreview.h`: `humanMocapWalk` asks for 2 gait cycles (fallback 1) and
  returns `stance`, `keyTime`, reference-rig `legs`, `cycles`.
- `apps/renderbench/VividHumans.h`: walkers apply `BvhWalkStanceLock` each frame (stance × walk weight)
  before the MetaHuman rig drivers / rig follow; reset while standing. Log line now reports gait cycles.
- `tools/renderbench/museum_mocap.py`: clips `35_05`, `16_15` (+ spares `35_03`, `35_01`), pinned SHA-256
  (verified against the mirror). `range__vivid.py`: shared path pace 1.25 m/s (naturals on Bruce: 35_05
  1.30, 16_15 1.21 m/s → cadence change < 5 %).
- Licence: CMU Graphics Lab Motion Capture Database (mocap.cs.cmu.edu, NSF EIA-0196217): "free to use … may
  include in commercially-sold products … may not resell this data directly". BVH conversion by B. Hahne
  (cgspeed), mirror github.com/una-dinosauria/cmu-mocap. Not committed; credit already on the hall sign.
  No Epic/UE template animation (Manny/Quinn) was used.

### Measurements (host simulation on Bruce, 60 s, pace 1.25 m/s, planted = stance weight > 0.95)

| clip | lock | gait cycles | planted slide straight | planted slide curve | max correction |
|---|---|---|---|---|---|
| 07_01 (old) | off | 2 | 5.6 cm/s | 15.5 cm/s | — |
| 35_05 | off | 2 | 5.7 cm/s | 14.7 cm/s | — |
| 35_05 | **on** | 2 | **0.5 cm/s** | **3.2 cm/s** | 6.0 cm (cap) |
| 16_15 | **on** | 2 | **0.3 cm/s** | **2.3 cm/s** | 6.0 cm (cap) |

Loops: 35_05 frames 25..305 (2.33 s, 2 cycles, mismatch 0.46 rad), 16_15 frames 52..332 (2.33 s).

### Tests actually run (Linux container, g++ C++20, single TU each, no full build)

- `tests/animation/bvh_walk_cycle.cpp` compiled with `Animation.cpp` and a minimal `Model::finalize`
  (diagnostic runner `/tmp/walktest/run_test.cpp`, not committed) — PASS, including new cases: stance data
  (cyclic, planted/swing), two-cycle loop (duration ×2, same speed, closed rotations, twice the plant onsets),
  four cycles on a 3.2 s capture rejected, run-time stance lock on a 1.2 rad/s curve (synthetic: skate
  0.159 → 0.100, correction ≤ cap, swing leg untouched).
- `g++ -fsyntax-only` of a TU including `apps/renderbench/VividHumans.h` — exit 0, no warnings with -Wall.
- Stage A tests re-run at this SHA: `test_bake_materials.cjs` PASS, `test_museum_outfit_overlay.py` OK.
- **NOT RUN:** CTest `motionweave_bvh_walk_cycle` and the full build (Mac offline); museum render / video of
  the walkers; Windows build. The visual "no longer robotic" judgement is **not verified** by a render.

### Progress (animation reporting rule)

| Subsystem | Status | Remaining |
|---|---|---|
| Multi-cycle captured loops | implemented in source, unit-tested (single-TU) | CTest on Mac |
| Stance detection (windowed, gap-joined) | implemented in source, measured on CMU | visual check |
| Run-time stance lock (BvhWalkStanceLock) | implemented in source, unit-tested + host simulation | Metal render of hall 6; turning-in-place at stops still pivots on the spot (not addressed) |
| Museum clip / pace | changed (35_05, 16_15, 1.25 m/s) | owner review in the walk |
| Strand grooms from UE | not implemented (blocked, see stage A) | DCC/commandlet route |

### Next (Mac queue when reachable)

1. Read `$BUILD_VOLUME/aiverse-buildq/done/vivid-1*.log` / `vivid-2*.log` (previous agent's jobs).
2. New job: build `aiverse_renderbench aiverse_motionweave_bvh_walk_cycle_tests` on this branch; `ctest -R
   'motionweave_bvh_walk_cycle|vivid_metahuman_adapter'`; regenerate the museum with fresh
   `museum_mocap.py` output; capture a 10 s walker sequence in hall 6 (both walkers through an ellipse end)
   and check the log line `mocap walk …(2 gait cycles)`.
3. Copy Bruce's outfit overlay (stage A) into `demos/museum/assets-incoming/metahumans/bruce/outfit/` and
   capture a Bruce close-up (jacket edges).
4. Possible follow-up: step-turns at the stops (whole-body ±70° yaw while standing still).

## Stage C — 2026-11-30: Bo / Bruce bald after the integration merge (regression from stage A's package step)

Code commits: `992df67e1` (core image), `474f28022` (coverage-preserving ≤ 2048 atlas). Reported on
`museum/integration` `2734d480b` (screenshots: Bo and Bruce without hair, beard and brows).

### Cause (measured on the Mac packages `$BUILD_VOLUME/AIVERSE-builds/material-showcase/metahumans`)

Coverage was NOT missing: every card material had its atlas baked into alpha. The baked alpha survives
only at mip 0. Fraction of texels ≥ 0.5 alpha (the core's MASK cutoff) per box-filtered mip level:

| package / atlas | mip0 | ½ | ¼ | ⅛ | 1/16 |
|---|---|---|---|---|---|
| bruce Hair_S_Casual 4096² | 0.082 | 0.077 | 0.073 | 0.030 | 0.017 |
| bruce Eyebrows 2048² | 0.012 | 0.011 | 0.005 | 0.001 | 0.000 |
| bo Eyebrows 2048² | 0.008 | 0.002 | 0.000 | 0.000 | 0.000 |
| ada hair_s_coil 1024² | 0.230 | 0.217 | 0.204 | 0.197 | 0.185 |
| taro hair 1024² | 0.137 | 0.115 | 0.105 | 0.093 | 0.077 |

Bo/Bruce come from the UE 5.7 companion exports (thin single-strand 4096² / 2048² atlases); Ada/Taro from the
5.6 ones (dense clumps, 1024²). The renderer has alpha-test coverage-preserving mips (`AlphaCoverageMips.h`,
`Model.cpp` upload), but (1) it disables them for an image used by any non-MASK material — the MASK core
shared its image with the BLEND fringe — and (2) `buildAlphaCoverageMips` refuses images above 4 Mpx
(4096² hair). So the 0.5 cutoff removed every strand beyond arm's length → bald.

### Fix (package step, shared with Studio; no runtime change)

- `bake_materials.cjs`: the `__coverage_core` MASK material gets its own copy of the coverage image (same
  pixels), so the renderer builds coverage-preserving mips for it.
- Hair atlases above 2048 are downscaled to 2048 with an alpha gain that keeps the source alpha-test
  coverage (`coverageDownscale`; Bruce hair 0.0820 → 0.0821).
- Checked with the engine's own `buildAlphaCoverageMips` on the new baked Bruce core images: hair
  0.0821/0.0827/0.0819/0.0830/0.0819/0.0833 (2048 → 64), brows 0.0121 → 0.0132, beard 0.047 → 0.048,
  mustache 0.092 → 0.091 — constant down to 64².
- Tests: `test_bake_materials.cjs` PASS (core own image with identical pixels; thin-strand downscale keeps
  coverage while a plain box filter loses every strand).
- Mac package step (job `a-hair-1`, HEAD `474f28022`): all four packages rebaked; every core has its own
  image (log lists core vs fringe texture indices). Its renders failed (`terra/TREE_PLACEHOLDER.gltf` missing
  in the private `mhfull` scene, not related to the fix); renders re-queued as `a-hair-2`.

### Stage C — Mac verification (2026-11-30)

- Cherry-picked `2734d480b` (Metal: Shader Graph texture parameters were appended to `aiverseSssThrough`, the
  model shader failed to compile and renderbench never captured) as `ac844ee9d`; merged `origin/main`
  `aace64723` as `820e368ab` (renderbench/museum conflicts take main; this branch had no changes there).
- Job `a-hair-3` (one renderbench per shot, ~7 min each; stopped early): "before" captures with the
  integration packages in `$BUILD_VOLUME/AIVERSE-builds/mhfull/hair3/shots/` (before-face/hair-{ada,taro,
  bo,bruce}, before-portraits, before-closeup). At 0.55 m the before heads still show hair (mip 0); the loss
  is distance-dependent, as measured.
- Job `a-hair-4` (HEAD `820e368ab`, one renderbench process, camera tour + `--video` 4 fps, ~8 min including
  the build): "after" with the rebaked packages `mhfull/baked-hair`. Log: all four portraits loaded from
  `baked-hair`. Frames in `mhfull/hair4/frames/`; picked stills in `mhfull/hair4/shots/`
  (after-face-*, after-hair-bo/bruce, after-portraits, portraits-before-after.png,
  bo-bruce-heads-before-after.png). Visually checked: Ada, Taro, Bo and Bruce all have hair; Bruce's beard,
  mustache and brows and Bo's brows are present; at portrait distance Bo's hair is dense (before: sparse
  bright strands).
- The job's own PNG step did not write the stills (they were extracted from the frames by hand). The hall
  walkers in that scene still pointed at the older `mhfull/baked` packages, so they are not evidence.
- **Not done:** the integration/main museum packages in `material-showcase/metahumans` are still the old bake.
  They are rebuilt by the next `run.command` / `museum_metahumans.py` run on a tree containing `474f28022`.
  Windows build not run.
