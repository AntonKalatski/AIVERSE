# WebGPU web: fixes after the Mac/A05s device check (2026-12-13)

Branch `claude/project-thread-s1a6d5`. Report (templates/mushrooms web build, main 85c96949): menu title / "How to
play" / "Difficulty" missing on WebGPU (Chrome Metal, A05s); A05s match missing programs
5cb669e83ecbfe64-8ef37d34f4dd3bf6 and b0b038fd5c6faca1-f034c77a4fc44b39 -> WebGL2 fallback.

- `engine/gfx/webgpu/GfxWebGPU.cpp`: viewport/scissor y flipped like GL (targets are in GL row order).
- `tests/webgpu/webgpu_smoke_app.cpp`, `tools/webgpu/smoke.mjs`: scissor corner regression.
- `tools/webgpu/record_misses.mjs --mobile 1`, `tools/webgpu/record_pack.sh` `MOBILE=1` + repack while misses remain.
- Docs: docs/webgpu.md "Device check fixes", skill aiverse-webgpu step 2.

Evidence (cloud, headless Chromium SwiftShader):
- `node tools/webgpu/smoke.mjs` PASS x3, `scissor=[0,257]` on webgpu, fallback, webgl2; with the old
  GfxWebGPU.cpp the webgpu case FAILs `scissor=[502,0]`.
- Mushrooms menu on WebGPU shows the title and "How to play" after the fix.
- Phone recording found both reported programs; pack 56 -> 71 programs (1,123,164 B); next record runs 0 misses
  desktop + phone, menu and `&map=0&spectate`.
- Web build with `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON` links clean.

Next: rebuilt mushrooms to project files webgpu-game-web/mushrooms/, Mac re-check (Chrome Mac, A05s; Safari).
