# Museum "wet / dirty shine" and lighting — handoff 2026-11-30 (branch museum/shine)

Base: `museum/integration` 7e2c00298 (merged again: 2734d480b, fd99be810 line). A/B branch `museum/shine-ab`
(= integration + renderbench A/B knobs + the Metal subsurface/graph fix) is the "before" binary.
Worktree `/home/claude/wt-shine`. All builds and renders on the owner's Mac (M3 Ultra, Metal) through
`$BUILD_VOLUME/aiverse-buildq` (jobs shine-1..6, scripts `$BUILD_VOLUME/aiverse-buildq/shine/prep.py`).
No C++ was built in the cloud container (single-TU `clang++ -fsyntax-only` checks only).

## Root causes (Metal A/B, renderbench stills, 1280x720, AE on, 90 warm-up frames)

Frames: before/A-B `$BUILD_VOLUME/AIVERSE-builds/buildq/shine-run/shots` (shine-2, museum/shine-ab 7b4d56fb7),
before set `.../shineab-runB/shots` (shine-4), after sets `.../shine-run3`, `-run5`, `-run6` (shine-3/5/6).

| Symptom | A/B that removes it | Cause (shared engine) |
|---|---|---|
| floors / pedestal tops near-perfect mirrors | half each with `screenSpaceReflections` removed and with `AIVERSE_MODEL_SSR=0` (floor diff 6.9 / 10.7 levels) | two SSR paths stacked on the same model pixels; PRISMA's without the G-buffer = one glossy recipe material for every upward pixel (cloth, skin) |
| readable mirrored sign on 0.75-rough concrete (range) | `AIVERSE_MODEL_SSR=0` | forward SSR glossy cone clamped to 3 % of the screen: a rough lobe sampled nearly sharp |
| matte walls like wet metal at night (hall 1) | `AIVERSE_REFLECTION_PROBES=0` | probe holds lamps / emissive panels that light nothing diffusely; no normalization to local light |
| upside-down lit corridor above the hall 1 door at night (owner screenshot 2); upside-down people in hall 6 | gone when Luma idles (no VIVID rig) | LumaWeave HDR composite indexed the direct-light texture by render-target uv; kernels write projected uv (Metal flip) |
| "dirt" on every wall | visible with every SSR / probe off | concrete albedo cloud/blot terms +-25..45 % (museum_textures.py) |
| night / dark room / lights-off flat and grey | AE x12.6 over EV 0 in hall 6 (at its maxEV clamp) | full eye adaptation + sky-lit haze from 0 m + nightGlow doubling emissive |
| TAA on/off | no change (mean ratio 1.00) | not a cause |

## Changes (SHAs on museum/shine)
- c406cb783 Metal: Shader Graph texture params into fs_main, not the subsurface helper (hall 6 stills aborted).
- 6d227c4cf cherry-pick of museum/shadows-stream 1d858883a (streamed exhibits as baked casters + walk collision,
  B-spline baked PCF, interior volumes, SSR cone from pixel roughness, VIVID studio rig as Luma sources).
- 4808cd798 PRISMA SSR `surfaceGBuffer` default 1, `PostFrame::forwardModelReflections` (no second reflection on
  forward-SSR model pixels), AE `darkAdaptation`/`darkEV`, calmer concrete albedo.
- 892b90a81 / 45c29c883 museum recipe: dark adaptation 0.6 above +3 EV, Night nightGlow 0, VIVID rig only near.
- 8fe2a1bd6 SSR footprint fade (GLSL+MSL forward, PRISMA), probe specular normalization (GLSL+MSL model shaders).
- e268a5971 honed floors 0.42..0.56, hall 4 floor not a mirror, roof dry concrete + puddles; atrium probe blend 0.3.
- 0cd3831f1 surface G-buffer written by the final (SSR-shaded) opaque pass when the forward SSR draws twice.
- fbfdb22cc sky-lit haze from 30 m (no grey veil indoors).
- 410ee2166 Luma composite indexes direct light by projected uv (MSL + GLSL).
- 2c76dbbd2 roof reflection probe.
- 40597f3ba renderbench `AIVERSE_BENCH_TIME_OF_DAY=<preset>` (stills start in a walk.timeOfDay preset) and
  `AIVERSE_MODEL_SSR=0` (A/B).

## Tests actually run
- Mac (shine-3): `aiverse_interior_volumes_test` OK, `aiverse_walk_controls_test` PASS (scene of the job).
- Linux: `museum_showcase.py --no-strata` + `museum_check.py` RESULT: OK (generator only).
- Metal renderbench stills listed above (exit 0). Not run: GL / Vulkan pixels, GLSL compile tests
  (`ssr_shader_compile`, `light_shaders_glsl`: need glslang/Vulkan, not configured on the Mac queue),
  Windows, Mac quick gate, walk-mode video.

## After-frames (shine-6, museum/shine bac5737db, Metal) and before/after montages

`docs/evidence/museum-shine-20261130/*.jpg` (left: museum/shine-ab 7b4d56fb7 = integration + Metal fix, right:
bac5737db; same cameras, AE on). Mean linear luminance before -> after: dark room 0.217 -> 0.084, hall 1 lights
off at night 0.370 -> 0.136, hall 1 door view at night 0.366 -> 0.229, range wall 0.244 -> 0.038 (wall no longer
lifted by reflections; AE), lit halls unchanged (hall 1 0.275 -> 0.286, hall 6 0.263 -> 0.294).
- Hall 1 door at night: no upside-down corridor above the door (Luma fix); corridor seen through the door.
- Hall 6: no mirror floor, no blotchy wall stains, people lit by the VIVID portrait rig (Luma sources).
- Range wall: no mirrored sign on the concrete.
- Floors: honed (blurred, dim reflections) in every hall incl. hall 4.
- Corridor: the rainbow light bands are on the ceiling where the lights are (before: mirrored onto the floor).
- Roof: dry matte deck with puddles (cams 10, 14).

## Open items
- Roof puddles read as dark wet patches: from eye height they mostly reflect the parapet / rim walls; the sky
  appears only at steeper angles (renderbench has no PhysicalSky environment for models; the roof probe holds
  the clear colour). A PhysicalSky -> model environment (EnvironmentIbl) hook in renderbench would give real sky.
- Hall 6 close-up was washed out with the rig at gain 1.0; gain 0.6 committed after shine-6 (not re-rendered).
- Dark room still shows the AE lift (maxEV clamp); darkAdaptation pivot +3 EV leaves lit halls alone.
- Night: LED strips + bloom still strong around fixtures (emissive 16 is the content's choice; bloom unchanged).
- Luma composite fix not rendered on Vulkan/GL; renderTargetFlipY=false devices are unaffected by construction.
- PRISMA SSR G-buffer default: performance not profiled; RT path unchanged (modelReflections off with RT).
- Not run: Mac quick gate, GL/Vulkan, GLSL compile tests, walk-mode video, Windows.
