# web-texture-budget-shared — initial handoff

Owner: build (helper in engine/render; render-resources note updated)
Branch/SHA: claude/project-thread-mm3bcr-texbudget @ d20e8aaba6aef7db2d628ffc7ebc350368fb7734
Issue: #484, last two items: budget for additions and streamed models, device memory detection.

## What changed

- `engine/render/ModelTextureBudget.h`: `applyModelTextureBudget(..., startCap)`; `ModelTextureBudgetLedger`
  (thread-safe, size limit only goes down, per-model entries, over-budget flag); `autoTextureBudgetMiB`.
- Renderbench: `configureTextureBudget()` at the start of initScene (option / URL, then recipe, then web auto from
  `navigator.deviceMemory` and touch); main model applied right after load (before additions and streaming);
  `SceneAssets::beforeUpload` for additions; `BenchStreaming::textureBudget` on the prepare worker for streamed
  models; report `textureBudget` (source, totals, per model) at shutdown; overlay line from the ledger.
- Docs: docs/renderbench-walk-web.md "Texture memory" rewritten; render-resources note; recipe key text; scene
  reference regenerated.

## Evidence (real runs in this container)

- `model_texture_budget` (run directly) passed: ledger order and cap carry-over, measure-only, auto mapping.
  `renderbench_scene_check` passed.
- Web build (Emscripten 6.0.13), headless Chromium + SwiftShader, textured test scene (not committed): main
  2048 px texture + addition with the same texture.
  - `?texture-mib=8`: main 21.3 -> 5.3 MiB (1024 px), addition 21.3 -> 1.3 MiB (512 px), total 6.7 MiB,
    no page or WebGL errors. docs/evidence/web-walk-iteration/texture-budget-shared.png.
  - Emulated `navigator.deviceMemory` 2: budget 128 MiB, source "auto (deviceMemory 2 GiB, desktop)";
    8: no budget.

## Not run / limits

- Streamed models (recipe `streaming`) not exercised in the browser; the hook shares the ledger tested above.
- Native renderbench build of the changed headers on this host not run (web build compiles them); Mac quick gate
  pending through the coordinator.
- deviceMemory is coarse (rounded, capped at 8 GiB by browsers) and Chromium only.

## Next

Land with target 4.1.0; close #484.
