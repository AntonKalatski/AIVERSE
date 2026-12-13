# Handoff: museum demo loading screen (branch `museum/splash`)

Feature manifest: `docs/features/renderbench-loading-screen.json`. Owner rules: AGENTS.md, render contract
(no new screen pipeline: the engine splash owns it), `docs/game-format.md` "Icons and splash" (block format).
Base: `origin/museum/integration` at `fd99be810`. Never merge into `main` from here; MAIN integrator squashes.

Request (user): «у демо должен быть лого движка при загрузке и плавная загрузка» — the museum demo
(`aiverse_renderbench --walk`, the Mac/Windows download) showed a black or frozen window while the scene,
MetaHumans, STRATA, shadows and the light grid initialised, then popped in.

## Stage 1 — code (SHA `c5b754171f1b792b9beb636d85e564037c7bb48b`)

Reuse, no second splash system: the walk is one more consumer of the engine's shared `splash::Boot`
(`engine/splash/SplashBoot.h`, used by the game / actor / voxel clients) with its default AIVERSE screen
(`splash::defaultBlock`, logo layers `engine/assets/branding/splash_*.png`, progress bar, crossfade).

- `engine/splash/SplashBoot.{h,cpp}` (generic, opt-in, existing users unchanged): `Hooks::stepUntil`
  (a step that returns false is called again next frame — worker jobs, sliced uploads, warm-up),
  `Hooks::stepProgress` (finished share of the running step, fills its weighted part of the bar),
  `Hooks::overlayFades` (overlay also runs while the screen fades); accessors `fading()`, `step()`,
  `opacity()`, `shownProgress()`. Off mode loops `stepUntil` inside init.
- `apps/renderbench/Bench.h`: `init()` split into `kInitSteps = 8` steps (`initStep`), weights
  3,3,4,1,2,1,3,5, labels RU · EN:
  0 scene — cameras, renderer, PRISMA; main model `loadModel` on a worker (file reads without platform state);
  1 exhibits — `SceneAssets::load` one model per frame (new first/count range), then VIVID recipe, light counts;
  2 shadows — point-shadow / bounce / probe-GI bake on a worker (progress = baked lights);
  3 lighting — animated geometry, Luma, dynamic GI (GPU objects, owner thread);
  4 light grid — cache decode or `StaticLightGrid::build` on a worker, upload on the owner thread;
  5 halls — report, walk collision, range, static geometryScene, LOD gallery;
  6 textures — main model `ModelUploadSlices` (~96 MB per frame), `uploadModel`, then renderer settings / walk bar;
  7 warm-up (screen only) — `BenchStreaming::settleStep` (new: `settle()` a slice per frame), VIVID humans of a
    wanted cell (`VividHumans::ready/readiness`, non-blocking `sync`), `warmModelPipelinesChecked` for every
    resident model, then real `draw()` frames under the screen until no shader/pipeline was built for 8 frames
    (`prewarming`: no walking, frames kept out of the stall histogram and the walk pacing).
  Without the screen `init()` runs the same steps back to back; the warm-up is skipped (frame 0 settles as before).
- `apps/renderbench/BenchSplash.h` (new): mode (`--walk` full; `--walk --capture` / autopilot: LoadingOnly;
  no `--walk`: never), block (`walk.splash` or `{"base":"engine","fadeOut":0.8}`), image reads through the
  hosted view (`HostedView::engineAssets` = build-tree engine assets, else `<scene>/engine/branding`),
  overlay with the engine `ImGuiLayer` (UI font, Latin + Cyrillic, density = framebuffer scale): "AIVERSE",
  subtitle (`walk.title`), stage + percent above the bar, all faded with the screen. `--splash-frames DIR`
  writes the frames of the screen and fade (one capture at a time, <= 960 px).
- `main.cpp`: init/frame/event/shutdown through BenchSplash; while loading only Esc (quit) reaches the demo.
- `tools/renderbench/museum_terra.py` copies `splash_*.png` into `<scene>/engine/branding` (Mac run.command
  and the Windows workflow both call it); the Windows workflow checks the logo is in the package.
- `tests/splash/boot_steps.cpp` (`splash_boot_steps`): stepUntil order, partial progress (0.5 of a 1-2-1
  weighted run), overlay through the fade, Off mode — on the headless CPU device.
- `CMakeLists.txt`: renderbench links `aiverse_splash`; the new test target.

Local checks (cloud container, no build per the session rules): `clang++ -fsyntax-only` of
`apps/renderbench/main.cpp` with `AIVERSE_BENCH_WALK/RANGE/VIVID` (only the pre-existing
`BenchStreaming.h:252` missing-initializer warning), of `engine/splash/SplashBoot.cpp` and the new test:
clean. `tools/msvc/check_string_limits.py`: 0 oversized pieces.

Tests: Mac build + `splash_boot_steps` / `splash_choice` + walk runs queued as `splash-1`
(`$BUILD_VOLUME/aiverse-buildq/done/splash-1.{status,log}`): **NOT RUN yet at this commit.**
Windows CI: push to `museum/windows-splash` (run 46398176834): **result pending.**

Known limit (not this branch's area): the hall-strata STRATA publish is one 4.1 s owner-thread call
(`a-integ-2` log: "hall-strata resident in 4381.9 ms (... publish 4122.0 ms)"); inside the warm-up it is one
long frame — the screen holds still for that time instead of a black window. Splitting it is STRATA work.

Next: read `splash-1`, look at the frames, fix what they show, record evidence in the manifest.

## Stage 1 — Mac evidence (queue job `splash-1`, tested SHA `3af2ea7107c06be6cb50c68e7944728914f1bf16`)

`$BUILD_VOLUME/aiverse-buildq/done/splash-1.log` (status 0), outputs `$BUILD_VOLUME/aiverse-buildq/out/splash-1/`.
Mac Studio M3 Ultra, Metal, museum scene of `.worktrees/buildq-integ`, `--profile full`, walk autopilot.

- Build `aiverse_renderbench` + tests: exit 0 (158 s). `ctest -R splash_(boot_steps|choice)`: 2/2 passed.
- Walk with the screen (`--splash full --splash-frames`): exit 0, report complete. Frames
  `docs/evidence/renderbench-loading-screen/00001_000115ms_load_s0_p000.png` (first captured frame, 115 ms: dark
  background, title, stage text, bar; the logo layers fade in) and `00311_003561ms_load_s2_p039.png` (3.6 s, shadow
  bake on the worker, 39 %, full AIVERSE logo). The window presented ~60 fps through steps 0-6.
- Step owner times / frames (walk with screen): scene 19 ms / 53 frames (model decoded on a worker), exhibits
  333 ms / 12, shadows 0.2 ms / 402 (bake on a worker, ~6.7 s wall), lighting 693 ms / 1, light grid 8 ms / 9,
  halls 612 ms / 1, textures 436 ms / 5, warm-up 2153 ms / 2069 frames.
- `--splash off`: exit 0, the old path (frame 1 blocked 7022 ms in `vivid.sync`). Still capture (no `--walk`): exit 0,
  `still.ppm` written, no screen.
- Problems found (fixed in stage 2): the bar stood at 87 % for ~25 s — the VIVID worker preparation had no
  progress and the real-frame warm-up never went quiet (30 s cap); the autopilot walked on under the screen;
  two 7.2 s / 6.6 s `render` frames at the end of the warm-up / start of the fade (not in `--splash off`).
- Windows CI run 46398176834 (SHA `974102d3f`): build + package green, `scene/engine/branding/splash_*.png` in the
  package, smoke exit 1 as expected; warning C4456 (`end` in `SceneAssets::load`) fixed in `3af2ea710`.

## Stage 2 — perf merge, real progress, shorter warm-up (SHA `bfe6a6d1049b895315c3bdda72a67249b3ef6264`)

Merged `origin/museum/perf` (`18c4e4169`: MetaHuman packages load in parallel on workers, GPU pass timeline);
perf's init changes ported into the step functions. VIVID prepare progress (package milestones, humans) and
texture-slice publication drive the "Персонажи" share; "Шейдеры n / N" counts `Renderer3D::gpuWarmStats`
jobs (models, additions and VIVID humans warmed); real-frame warm-up "Прогрев кадра" capped at 8 s with a log of
what each frame still builds; autopilot held under the screen; weights by wall time (2,2,6,1,1,1,2,12).
User reports to verify with `splash-2`: bar stalls on characters / shaders; pink screen after loading.
Tests: syntax check only at this SHA; Mac job `splash-2` queued: NOT RUN yet.

## Stage 2 — Mac evidence (queue job `a-splash-2`, tested SHA `62afc043bad6e14f6da181da7556297c9e56f4ed`)

`$BUILD_VOLUME/aiverse-buildq/done/a-splash-2.log` (status 0), outputs `out/splash-2/`. Build 130 s, `splash_boot_steps`
passed. Three launches of the same binary (autopilot walk, `--profile full`): 1 = first after the build (with
`--splash-frames`), 2 = second, 3 = `--splash off`.

- Launch 1: warm-up phases at +11.2 s (halls settled), +15.0 s (characters), 140 -> 198 pipeline jobs, 187 still
  compiling at the 15 s cap, pipelines ready +30 s; then `render` frames of 16.8 s, 7.1 s, 11.8 s, 10.7 s around the
  fade (first-use synchronous compiles of variants the model warm-up did not cover). Fade frame
  `docs/evidence/renderbench-loading-screen/03143_060558ms_fade_s8_p100.png` (logo crossfading over the atrium),
  first walking frame `03153_061390ms_walk_s8_p100.png`: correct colours, no pink in any captured frame (455 frames
  from load, fade and walk). The long frames are where nothing is presented for seconds.
- Launch 2: halls +5.3 s, characters +9.1 s, 222 jobs, 79 still pending at 15 s, pipelines +24.1 s; no frame over
  125 ms after the fade (framePacing max 125 ms, p99 101 ms).
- `--splash off`: `[metal-assets] libraries=0 sourceMisses=266 pipelines=357 pipelineFailures=0 archive=0` — every
  shader compiled from source at runtime.
- Bar: `01112_016130ms_load_s7_p088.png` shows "Шейдеры · Shaders 15 / 140 88 %": the pending-count progress stood
  still while new jobs queued (fixed in `550e14014`: finished jobs counted from drops of the pending count).

## Stage 3 — merge museum/perf 936f0d9 (main + shine in the steps), progress fixes (SHA `550e14014c6ef08cfa2eff031b44959565404a61`)

`ece839fe7`: perf's Bench.h / VividHumans.h / Renderer3D.cpp taken (shine re-applied in the init steps, pass-variant
pipeline warm-up, VIVID humans warmed before their first draw, Metal runtime pipeline cache in
~/Library/Caches/AIVERSE/metal); splash stage 2 re-applied on top (VIVID prepare units, readiness, labels,
weights, 8 s real-frame cap, autopilot hold). `550e14014`: shader progress from finished jobs.
Mac job `a-splash-3` failed before building: `error: cannot open .git/FETCH_HEAD: No space left on device` (Mac
internal disk full; `gate-main-1` failed the same minute); resubmitted as `a-splash-3b`. NOT RUN yet.

## Stage 4 — the «Персонажи» hang (SHA `d1e6c2c4f`, `4d619720e`), evidence `a-splash-3b` / `a-splash-4`

- `a-splash-3b` (SHA `21cb888a2`, = `550e14014` + docs): both launches stood at «Персонажи · Characters»
  until the windows were closed (`complete false`; VIVID prepared on workers in 2.35 s, never published).
  Cause: perf's `VividHumans::sync` publishes a human only once `warmModelPipelinesChecked` is no longer
  Pending; under the screen nothing drew, so `Renderer3D::pollPendingModelPipelineJobs` never ran and the jobs
  never finished. Fix `d1e6c2c4f`: the character phase polls pending pipeline jobs every frame, sets the pass
  variants before the humans warm, and moves on after 45 s at most. `4d619720e`: hall pipeline warm-up shows
  «Шейдеры залов n / N».
- `a-splash-4` (SHA `4d619720e`, two launches, before the one-launch rule): no hang, both reports complete.
  Cold launch (fresh `AIVERSE_METAL_SOURCE_SALT`, empty pipeline cache): halls settled +10.9 s, characters cap
  reached (mh-bo pipelines still compiling at 45 s), model pipelines 20 s cap, first interactive frame +114 s,
  render frames of 16.6 / 15.2 / 34.3 s (synchronous Metal source compiles at first use). Warm launch: halls
  +2.4 s, characters +35.9 s, first interactive +37.4 s. `[metal-assets] libraries=0 sourceMisses=199`: every
  shader compiles from source at runtime; the runtime pipeline cache could not be written ("No space left on
  device" on the Mac's system disk, the same error that failed `a-splash-3`).

## Stage 5 — packaged Metal IR libraries for renderbench (SHA `be7314f2d`)

`tools/metal/precompile.py --client-args/--env/--timeout/--libraries-only`: one capture launch, xcrun-compiled
libraries packaged into `<content>/engine/metal`; renderbench resolves them under `<scene>/engine` or
`AIVERSE_BENCH_ENGINE_DIR`. Queue rule from the user: one app launch per job (the cold first launch only).
`a-splash-5`: the cold launch + capture + compile; next job: one cold launch with the packaged libraries.
