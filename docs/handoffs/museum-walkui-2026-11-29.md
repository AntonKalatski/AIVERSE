# Museum walk UI, light switches, grass/horizon jitter — handoff 2026-11-29

Branch `museum/walkui` (worktree `/home/claude/wt-walkui`), based on `feature/material-showcase-20261129`
37ca4e6d0; merged `origin/museum/geometry` 7a73ba8ec (switch data) and `origin/main` 456400e38.

| Commit | What |
|---|---|
| 649267392 | Stage: time-of-day bar, light switches, engine relighting APIs, sky/TAA jitter fixes |
| 76a7133b6 | Merge `origin/museum/geometry` (walk.switches data, autoExposure in walk) |
| eb63ae961 | Merge `origin/main` |
| 99c6134c0 | `aiverse_walk_controls_test`, feature manifest `docs/features/museum-walk-controls.json` |

## Changes

**Bottom bar** (`apps/renderbench/WalkBar.h`): engine `render::ImGuiLayer` with the engine UI font
(`engine/assets/fonts/ui.ttf`, Latin + Cyrillic; CMake passes `AIVERSE_BENCH_ENGINE_ASSETS`). Generic:
a row of groups, each with a title, buttons (label, number key, press, active) and at most one slider;
labels are data. Drawn after PRISMA (not post-processed, not in TAA history), skipped in autopilot.
Input: while the mouse is released, mouse events go to ImGui first and a click over the bar never
captures mouse-look; while mouse-look is captured, the bar is drawn semi-transparent with
`NoInputs` and only the number keys act. Centre dot while captured; centre hint line for switches.

**Time of day** (`WalkTimeOfDay.h`, data `demos/museum/time-of-day.json`, referenced from
`scene.json` `walk.timeOfDay` — `run.command` adds the reference; an inline object works too).
Buttons «Утро · Morning», «День · Day», «Вечер · Evening», «Ночь · Night», keys 1–4. Smoothstep blend
over `blendSeconds` (1.5) of: sun direction (renormalized lerp), sun colour/intensity, sky/ground/fog
colour, clear colour, `Lights::setNightGlow`, physical-sky `sunRadiance`/`coverage`/`haze`, volumetric
density/tint/ambient. Dynamic GI environment is published once per switch
(`DynamicGiHost::setEnvironment`; every probe retraces while the blend runs). Missing preset fields
keep the scene recipe value; Day equals the recipe. Night: moon-level light (0.12, bluish, from above)
plus `nightGlow` 1; the LED slots and point lights carry the halls.
No shared time-of-day preset existed (searched: `GameLights` day/night is tied to game `Rules` and an
RTS clock; physical sky has no time-of-day input — it follows `Lighting::sunDir`; `setPhysicalSkyTime`
is the cloud animation clock and is left as is).

**Tree timeline hook** (for `museum/trees`): `Bench::registerTreeAge(std::function<void(float)> setAge,
std::vector<std::pair<std::string,float>> stages = {}, float initialAge = 1)` — marked
`HOOK (tree growth/death timeline …)` in `apps/renderbench/Bench.h`. It adds a «Дерево · Tree» group
with a 0..1 slider and one button per stage; nothing is shown without a registration. No tree logic
or collision here. `WalkTree.h` should call it from `Bench::init` (after or before `initWalkBar`).

**Light switches** (`WalkSwitches.h`, `scene.json` `walk.switches`, accepted schema):
```
{ "id": "hall1", "label": "optional",
  "position" | "pos": [x,y,z], "normal": [x,y,z] (optional; only usable from the front),
  "lights" | "pointLights": [pointLights[].id | pointLights[].name | index],
  "emissive" | "emissiveMaterials" | "materials": [{"model": "museum.gltf"|"detail.gltf"|<models id>, "node": <node>} | "<material name>"],
  "emissiveOff": 0..1 (default 0), "rocker": node (default "SwitchRocker_<id>"), "rockerDegrees": 12,
  "on" | "initiallyOn": true }
walk.switchReach (1.5 m), walk.switchFadeSeconds (0.3)
```
Look within 1.5 m and ~20° of the view centre → hint «E / клик — свет · (вкл./выкл.)»; E (walking; in
fly mode E is “up”, so only the click) or left click while captured toggles. Fade 0.3 s (smoothstep):
grid lights via the new engine API, the dynamic light list, emissive nodes (their materials are cloned
per switch at init so a material shared with other rooms keeps glowing), rocker node rotated about its
local X via a per-node world override (`SceneAsset::nodeOverride`, main model `Bench::mainNodeWorld`).
Dynamic GI light intensities are republished once per toggle (`DynamicGiHost::setLightScales`).
No click sound: renderbench has no audio path (not added). Against the generated scene (merged
generator): 7 switches, 20/20 light ids resolve, 62/62 emissive nodes and all 7 rockers exist.

**Engine APIs (shared, genre-free)**
- `StaticLightGrid::indexLights(lights)` / `setLightScale(light, rgbScale, &changedTexels)`: finds every
  radiance record of a light (one per overlapped cell, by position+radius, so it also works on a
  cache-decoded grid) and rewrites only its RGB; layout, cell lists and baked shadow offsets unchanged.
- `LightSystem::updateStaticLightGrid(grid, changedTexels)`: re-uploads only the atlas rows holding the
  changed texels (`updateTextureRegion`, queue-ordered on Metal); full upload as fallback.
- `DynamicGiHost::setEnvironment(d, env)` / `setLightScales(d, scales)`: runtime republish; after the
  first convergence the host keeps presenting while probes retrace (`relighting`): CPU samples the
  refilling atlas, GPU draws without the overlay until it can present. Before, `update()` returned
  false until convergence, which would have frozen the frame.
- `PostFrame::resolvedJitter` (see horizon fix).

**WalkHost**: rendering interpolates the eye between the last two fixed 60 Hz steps (removes position
judder on 120 Hz displays, one step of latency). Window title and README list the new controls.

## Findings: anti-aliasing in `--walk` (grass shimmer, «может быть не включил антиалиасинг?»)

- `--walk` runs `--profile full` → `PrismaScreenLighting` wrapper + PRISMA at High quality, HDR on.
- The authored `temporalResolve` effect (canonical PRISMA TAA) is **inert**: it needs
  `AIVERSE_PRISMA_TEMPORAL=1` (and `AIVERSE_PRISMA_JITTER=1` for jitter); run.command sets neither.
  Because canonical temporal is not requested, the **legacy TAA of `PrismaScreenLighting` is active**:
  8-phase Halton jitter, history reprojected by camera matrices only (no object velocity), depth
  validated per tap. SMAA runs afterwards in PRISMA.
- No MSAA / alpha-to-coverage exists in the renderer scene pass. The meadow grass from
  `aiverse_terraweave_vegetation` is **geometric blades** (half width 1 cm, 3 segments, tapering tips),
  not alpha-tested cards, so alpha-coverage mips do not apply to it (they do apply to the Mask leaves
  of the tree: `alphaCutoff` 0.38, `preserveAlphaCoverage` default on). The exported grass has no wind
  (no presentation/`canopyWindGraph` in the export, no `materialGraphs` in the recipe), so wind vs TAA
  reprojection is not the cause here.
- **Defect** (shared, `engine/render/PrismaScreenLightingShaders.h`): on any depth edge the legacy TAA
  accepted only history taps of exactly the same receiver (tolerance 3 cm at 5 m). Sub-pixel blades
  change receiver (blade ↔ soil) between jitter phases, so history was rejected and the raw jittered
  sample was shown — the jitter itself produced the shimmer; even when accepted, edge weight 0.55 kept
  only ~2 of 8 phases. Fix: on depth edges accept taps whose depth lies inside the pixel's current 3×3
  depth range, clip to mean ± 1.25σ (inside min/max) and use weight 0.82, falling back towards 0.55
  with fast reprojection (≥ 4 px). Non-edge pixels unchanged.
- Not changed: the canonical PRISMA TAA opt-in policy (a global decision for all games). A/B on Mac:
  `AIVERSE_PRISMA_TEMPORAL=1 AIVERSE_PRISMA_JITTER=1 ./run.command walk` switches to the canonical
  path (velocity, reactive mask) instead of the legacy wrapper.

## Findings: horizon jitter in fly mode («горизонт дёргается»)

The physical sky runs inside `Prisma::resolve`, which the legacy TAA calls **after** it has written the
unjittered history back into the scene colour; the sky still received the jittered `viewProj` and the
jittered depth, so the horizon (and sky silhouettes) moved by the Halton offset every frame, unresolved.
Fix: `PrismaScreenLighting` passes `PostFrame::resolvedJitter`; `PhysicalSky` removes it from the
projection (rows 0/1 −= jitter·row 3) and reads the scene depth at the matching offset
(`world.zw`). With canonical TAA the sky runs before the resolve and `resolvedJitter` stays 0. Local fog
(`Prisma` fog pass) has the same ordering and was not changed.

Dark room / lights off: the merged geometry branch adds `autoExposure` to the museum postfx and
`AIVERSE_PRISMA_AUTO_EXPOSURE=1` in `run.command walk`, so eye adaptation follows switches and night;
without that flag exposure is fixed.

## Tests really run (Linux x86_64, GCC 13, this worktree)

- `aiverse_static_light_grid_test` (CMake target, `/home/claude/build-walkui`): all sections PASS,
  including the new relighting block (records found, only records rewritten, shadow offsets kept,
  no-op detection, invalid input rejected).
- `aiverse_walk_controls_test` (new): PASS; with `/home/claude/walkui-run/scene2/scene.json` generated by
  the merged `museum_showcase.py`: 7 switches, 20/20 light references, 0 warnings. A Python check of the
  same scene: 62/62 emissive nodes and 7/7 rocker nodes exist in museum.gltf/detail.gltf; no glTF mesh
  is shared between nodes.
- GLSL compile of the changed shader bodies (legacy TAA, bounce, scatter, physical sky) as GLSL 330 core
  on Mesa llvmpipe 25.2 through EGL surfaceless (ad-hoc checker outside the repo): all OK.
- Compile checks with the real build flags (`-Wall -Wextra -Wpedantic`), no warnings:
  `apps/renderbench/main.cpp` (full object before the merges, `-fsyntax-only` after),
  `engine/render/{Lights,PhysicalSky,PrismaScreenLighting}.cpp` (objects, then syntax after the merges).
- NOT run: linking/running `aiverse_renderbench` on Linux (the shared 2-core host with other agents'
  builds could not finish the 450-object runtime; compilers were OOM-killed), MSL compilation, any GPU
  frame, Mac quick gate, interactive walk.

## What the coordinator must check on Mac (Metal)

1. Build `aiverse_renderbench` (BUILD_VOLUME tree); `./run.command walk`. Bottom bar visible with readable
   Cyrillic; buttons clickable after Esc, a click on the bar does not capture the mouse; keys 1–4 work
   while captured; blend ~1.5 s; night shows LEDs/point lights, moonlit sky; GI rebuilds (brief dip).
2. Fly (F) and look at the horizon: no line wobble. Walk to the atrium meadow: grass shimmer reduced,
   no new ghost trails behind railing/tree silhouettes when turning quickly; compare
   `run.command diag` temporal noise with the previous 1.52 (atrium) / 0.61 (hall 1).
3. Switches: hint at each hall entrance within 1.5 m, E/click toggles, rocker flips, room lights fade in
   0.3 s with their shadows, LED strips dim only in that room; stderr has no «not found» lines; the
   dark room with the light off stays dark and eye adaptation reacts.
4. Shader compile on Metal (MSL of the legacy TAA and physical sky changed) — any pipeline error fails
   the run with `screen lighting`/`physical sky` in the message.
5. `walktest` still completes (autopilot hides the bar).

## Next

Mac verification above; then captures for publishing. Tree agent: register through the hook.
