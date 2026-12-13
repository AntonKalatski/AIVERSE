# Museum walk performance and startup (branch museum/perf, 2026-11-30)

Owner: perf agent. Base: origin/museum/integration fd99be810 + origin/museum/shine, then origin/museum/splash
(loading screen) and origin/main aace64723 merged in. Mac build/run queue (BUILD_VOLUME), Apple M3 Ultra, Metal, 1920x1080.

## Stage 1 — instrumentation, Luma CPU/GPU serialisation, startup breakdown

### Code (all shared engine / renderbench host code, opt-in diagnostics)
- `gfx::Device::enableGpuPassTimeline / setGpuPassLabel / takeGpuPassTimeline` (engine/gfx/Gfx.h), Metal
  implementation in engine/gfx/metal/GfxMetal.mm: stage-boundary timestamps on every render / compute encoder,
  one pooled counter sample buffer per frame, labels from the frame section current at encoder start.
  Note: sampling serialises encoders noticeably (walk p50 30 ms with it vs 24 ms without) — diagnostic only.
- `Renderer3D::section(name)` (Renderer3D.h/.cpp): CPU ms per frame section + the GPU label; a frame over
  `AIVERSE_RENDER_SLOW_MS` (100) prints `[render] slow frame: ...` with the section breakdown.
- PRISMA (Prisma.cpp, PrismaScreenLighting.cpp) and Luma (LumaWeavePostProcess.h) set GPU labels per effect.
- renderbench: `AIVERSE_GPU_PASSES=1` (apps/renderbench/GpuPassStats.h: per-label GPU share, overlapping
  encoders share each interval), `AIVERSE_FRAME_TRACE=<file>` (JSON lines per frame: interval, body, scopes,
  camera pose, device serial + GPU lines), `scene.submit/*` sub-scopes, `[init] step ... wall` and
  `[startup] first interactive walk frame at +T s` (process start = static init), report keys
  `firstInteractiveSeconds`, `initSteps[].wallSeconds`, `pipelineBuild`, `vividPrepareMs`, `gpuPasses`.

### Fixes
- **Luma moving lights serialised CPU and GPU every frame**: `LumaHost::update` waited for the GPU
  (`waitForSubmittedGpuWork`) whenever the previous Luma dispatch was pending, i.e. every frame the corridor
  lights were published. `LumaWeaveScreenMetal::poll` now treats a dispatch of an earlier, submitted frame
  as confirmed on Metal (one queue, tracked hazards, retained resources: later commands run after it).
  `AIVERSE_LUMA_QUEUE_ORDERED=0` restores the wait. Vulkan keeps the fence path.
- VIVID: MetaHuman packages load in parallel workers; a walk no longer blocks its first frame on them
  (the loading screen waits via `vivid.ready()`); per-package timing lines.
- glTF: embedded images (MetaHuman .glb) decode in parallel (ModelGltf.cpp `decodeEmbeddedParallel`).
- Automatic light cache: `<scene>/.cache/lightgrid-<key>.avgic` (key: lightCacheKey + name/size/sampled
  content of the scene geometry files); a hit skips the static point-shadow / bounce bake.
- Metal runtime pipeline cache (MetalShaderAssets.h): per-device binary archive in ~/Library/Caches/AIVERSE/metal.
  **Serialization fails on the queue Mac** (`Failed to generate machO ... cannot write ... MTLCompilerService`),
  so it currently gives nothing; kept (harmless) while the package-time path below is verified.

### Evidence (Mac queue job perf-2, tested SHA 1208e3fd6, logs $BUILD_VOLUME/aiverse-buildq/out/perf)
Walk autopilot, sweep 3, 5743 frames, no GPU timeline:

| run | p50 | p95 | p99 | max | scene.submit mean | movingLights mean |
|---|---|---|---|---|---|---|
| integ baseline (fd99be810, user log) | 18.4 | 34.1 | 44.8 | 118 | 5.8 | (inside) |
| perf, Luma wait restored (`AIVERSE_LUMA_QUEUE_ORDERED=0`) | 29.6 | 66.9 | 76.1 | 424 | 9.09 | 6.65 |
| perf (queue-ordered Luma) | 23.8 | 61.0 | 71.6 | 236 | 2.83 | 0.25 |

The A/B isolates the Luma wait (-6.4 ms CPU per frame, p50 -5.8 ms). The branch as a whole is slower than
the integ baseline because it includes museum/shine's shading (forward SSR replay + surface G-buffer,
probes); GPU share per pass is measured in stage 2.

Startup (loading screen, autopilot), perf-2 launch-1 / launch-2:
- step 0 scene 2.3 s, 1 exhibits 0.4 s, 2 shadows 3.6 s (0 with the light cache), 3 lighting 0.8 s,
  4 light grid 0.7 / 0.35 s, 5 halls 0.5 s, 6 textures 0.5 s, **7 shaders 26 s**; first interactive 35.3 s / 31.5 s.
- `[render] slow frame` lines show the cause: model programs compiled **synchronously** on first use in pass
  variants the warm-up never compiled (Luma material / surface receivers, surface G-buffer MRT, SSR capture
  replay, reflection-probe permutation after the probe bake): single frames of 8-37 s.
- Later runs on the same machine reached the first frame at 6.1 s (OS Metal compiler cache warm).

## Next
Stage 2 (in progress): warm-up of all pass variants (`Renderer3D::PipelineWarmVariants`, VIVID humans warmed
before publish), package-time Metal libraries (`tools/renderbench/museum_metal.py`), cold-launch measurement
with `AIVERSE_METAL_SOURCE_SALT`, GPU share per pass.

## Stage 2 — startup (handed over to the coordinator, HEAD 0a2a67893)
1. Done (pushed): pass-variant pipeline warm-up (`Renderer3D::PipelineWarmVariants` / `PipelineWarmForms`), VIVID humans warmed before publish (jobs polled; 10 s bound for the whole wave — c990951f2 fixed the «Персонажи» hang of 936f0d9bc), warm-up stuck-job detection (no progress 4 s), VIVID culling (pose/draw and studio Luma lights outside the frustum), automatic light cache (content-keyed), parallel MetaHuman/glTF decode, `AIVERSE_METAL_SOURCE_SALT` cold diagnostic, `museum_prepare.py` (one launch) + run.command "prepare" step, `AIVERSE_BENCH_EXIT_AFTER_LOAD`.
2. perf-7 (SHA before 0a2a67893) = cold first launch: init steps 0-6 end +7.8 s (shadow bake 3.8 s without light cache), halls settle +14.9 s, VIVID ready +27.7 s, first interactive +42.5 s; warm-up left 120 pipeline + 160 colour-variant jobs pending (no progress). Shader/pipeline compilation dominates; walk frames 8-37 s `[render] slow frame` = synchronous compiles of variants still missing from the warm-up (mirror, Luma receivers, gbuffer/captureReplay after probe bake).
3. Bugs found in perf-7 and fixed in 0a2a67893 (NOT yet verified on the Mac): museum_prepare.py did not pass `env` to renderbench (no source capture -> 0 libraries, no exit-after-load -> full 210 s run); exit-after-load now ends 10 frames after the warm-up (`view=cameras.size()` drain).
4. Metal runtime binary archive: serialization fails on macOS 15.6 / M3 Ultra ("missing 'vertex' stage in pipeline no. N") even after skipping vertex-less / depth-only / ICB descriptors -> now opt-in only (`AIVERSE_METAL_SHADER_CACHE=<dir>`); packaged metallibs (prepare) are the default path.
5. Frame pacing (perf-5 walk, warm, c10980ade-era): p50 30.4 / p95 96.6 ms — slower than integ because main now carries shine's VIVID studio Luma lights (receiver passes + Luma compute most frames); e2eda840c culls rigs outside the frustum (unmeasured). Luma queue-ordered fix measured: -6.4 ms CPU/frame (perf-2 A/B).
6. Queue: req/perf-8.job (ONE launch: first launch of the prepared scene + autopilot walk) is queued but was written for the prepare output of perf-7, which produced no libraries — re-run perf-7 (now fixed) first, or treat perf-8 as "light cache only" warm launch. perf-6 is a no-op.
7. Open: verify prepare (libraries count, exit time), cold vs prepared first launch, GPU share per pass (AIVERSE_GPU_PASSES=1, frame_trace_report.py), Luma receiver scissor, Windows CI run 46431222824 (museum/windows-perf) result, feature manifest docs/features/render-frame-perf.json still the scaffold.
