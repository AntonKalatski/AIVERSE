# renderbench-gi-webgl2 — stage 1 handoff

Owner: lighting (DynamicGiHost) with the renderbench host. Issues: #485 item 1, #486 item 7.
Roadmap: lighting/renderbench-gi-webgl2, target 4.1.0. Branch: claude/project-thread-mm3bcr-gi
(on top of the renderbench scene check branch). Stage commit: 27b0a0d359.

## What changed

- `engine/render/DynamicGiHost.h`: `maxProbesPerFrame` (1..1024; default max(4, probes/240) up to 64),
  `indirectIntensity` (0..16) applied to published copies of the environment and lights, `showWhileConverging`
  (CPU atlas bound before convergence), CPU progress log every 10 % and `progress()`.
- `apps/renderbench/Bench.h`: walk overlay and warm-up honour `showWhileConverging`; report
  `dynamicGiProgress`, `dynamicGiMaxProbesPerFrame`.
- `apps/renderbench/RecipeCheck.h` rules and regenerated `docs/renderbench-scene-reference.md`.
- Docs: `docs/renderbench-walk-web.md` "Dynamic GI on WebGL2"; stage note in `docs/agents/lighting.md`.

## Test evidence

- Web renderbench (Emscripten 6.0.13), headless Chromium SwiftShader, test room with an 8x3x8 CPU grid:
  `[gi] CPU probes 20/192 traced (10%)` ... `192/192 (100%) at 31.8 s`, then `[capture] walk still after 77
  frames (dynamic GI converged)`. Captures `docs/evidence/web-walk-iteration/gi-indirect-x2.png` and
  `gi-indirect-x0.png`: upper-frame mean RGB 87.4/106.2/144.1 (x2) vs 78.8/98.2/137.8 (x0) with auto exposure on.
- `tests/renderbench/scene_check_test.py` passes with the new keys.
- Not checked: `showWhileConverging` visually; native GPU GI; museum frame time; Mac quick gate.

## Next

Stage 5: post defaults (lensDistortion auto-fit scale, lensFlare defaults with a bright HDR sun,
auto-exposure interior preset) and a note on geometry seams / T-junctions.
