# web-walk-stats-textures — initial handoff

Owner: build (texture budget helper in engine/render: render-resources area note added)
Branch/SHA: claude/project-thread-mm3bcr-preflight @ 9b9b90897e5e8b4e32365a832c5bdad1609c38e5
Issue: #484, the items left after stage 8: toolchain preflight / browser smoke, per-pass timing in the UI,
staged texture memory with a working lower tier.

## What changed

- `tools/web/smoke.mjs`: Chromium cold + repeat visit of a served build; ready on the renderbench
  `[init] warm-up` line, `--ready <regex>`, or `Module.calledRun` + WebGL2 canvas for custom hosts; reports
  startup seconds, isolation, WebGL2, errors; known-failure hints with fixes (heap views not exported, Emscripten
  3.1.x `timeout_high`, COOP/COEP, runtime methods, wasm MIME / LinkError, shader link, no WebGL2, context lost,
  abort / memory). CTest `web_smoke_hints` (node, no browser).
- Walk stats overlay: `apps/renderbench/WalkStats.h`; `?stats`, `--stats`, recipe `walk.stats`. Frame pacing
  p50 / p95, CPU section means / p95 (FrameStalls `onFrame` hook), CPU sum vs frame, GPU per pass from the
  GpuPassStats timeline (`onFrame` hook; requested automatically, exists on Metal) or an explicit "not
  available" line, texture memory line. WalkBar gets an `overlay` drawn even when the bar is hidden.
  CTest `walk_stats`.
- Texture budget: `engine/render/ModelTextureBudget.h` (`applyModelTextureBudget`, `halveRgba8`,
  `modelImageGpuBytes`); renderbench applies it to the main model before the first upload (`textureBudgetMiB`,
  `--texture-mib`, `?texture-mib=`; report `textureBudget`; console `[textures]`). CTest `model_texture_budget`.
- Docs: docs/renderbench-walk-web.md (URL table, "Startup smoke test", "Texture memory"),
  docs/agents/render-resources.md note; scene reference regenerated; recipe check knows `walk.stats` and
  `textureBudgetMiB`.

## Evidence (real runs in this container)

- Unit tests run directly: walk_start, geometry_inputs, walk_stats, model_texture_budget passed;
  web_smoke_hints, web_stage_static, renderbench_scene_check passed.
- Web build (Emscripten 6.0.13), headless Chromium + SwiftShader: `smoke.mjs` on the example scene: cold
  ready 16.4 s, repeat 10.3 s, isolated, WebGL2, 0 errors (software GL, times only show the plumbing).
  A test page reading an unexported `HEAPF32` fails with exit 1 and the heap-view fix.
- Textured test scene (2048 px checker, not committed): `?stats` and `?stats&texture-mib=1` from the same pose:
  21.3 MiB -> 0.3 MiB, reduced to 256 px, no WebGL or page errors, texture still sampled with mips.
  docs/evidence/web-walk-iteration/stats-texture-budget.png.

## Not run / limits

- Native renderbench build of the changed headers on this host (the web build compiles them); Mac quick gate
  pending through the coordinator. GPU per-pass rows on Metal were not seen here (no Mac).
- Budget covers the main model only; additions and streamed models are not budgeted; compressed images are kept.
- No automatic memory detection: the budget is explicit (recipe / URL).

## Next

Land with target 4.1.0; comment on #484.
