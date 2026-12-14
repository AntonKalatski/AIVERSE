# WebGPU web: mobile bandwidth (2026-12-13)

Report: Mac/A05s, mushrooms match on WebGPU ~37 fps after adaptive quality dropped to shadows 1 lights 1
materials 0; WebGL2 ~59 fps. Branch `claude/project-thread-s1a6d5`.

Changes in `engine/gfx/webgpu/GfxWebGPU.cpp`:
- Direct present: screen passes render into the canvas texture, CSS `scaleY(-1)` on the canvas, no blit.
  `?webgpublit=1` keeps the old path.
- Screen depth is Depth24Plus, stored only once a screen pass loads it. `?webgpudepthstore=1` always stores.
- `?webgpustats=1`: per-frame counts every 120 frames, plus GPU ms per pass kind.

Evidence (cloud, headless Chromium SwiftShader, mushrooms in /tmp build):
- Counts per frame: passes 2.8, screen 1.1, draws 33, pipelines 20, bind groups 67, new groups 0.5, 2.84 Mpx.
- SwiftShader GPU ms per frame (not representative of Adreno): direct 332.4 with blit 0, versus old path
  338.9 with blit 8.65.
- `tools/webgpu/smoke.mjs` PASS x3: capture equals screenshot on the direct path, and the scissor check passes.
- Match and menu screenshots on desktop and phone are oriented correctly. A mouse click on "Hard" selects it
  on both WebGPU and WebGL2.
- Web build with `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON` links clean.

Not measured: the effect on the Adreno itself. Next: on the A05s, compare fps with `?webgpustats=1` against
`&webgpublit=1&webgpudepthstore=1` and against `?gfx=webgl2`. If WebGPU still trails WebGL2, make WebGL2
the default for that GPU class (adapter info), as the coordinator suggested.
