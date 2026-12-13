# webgpu-web — W2 part 2 handoff (the game draws on WebGPU)

Branch: claude/project-thread-s1a6d5. Stage commits: b1431a39 (mips, readbacks), c86d2d4d (game on WebGPU),
merge of main 8e548750; this handoff and evidence follow. Owner: render (engine/gfx). Details: docs/webgpu.md
(section "W2 result, part 1", bullets from "Mips and readbacks").

## What changed
- engine/gfx/webgpu/GfxWebGPU.cpp: auto mips (internal downsample pass), all async readbacks, pack misses go
  to `Module.aiverseWgslMisses` with a valid handle (draws skipped), per-stage bind group visibility, programs
  over the per-stage texture/sampler limits fail creation, `hardwareFragmentSamplerLimit()`.
  Fixes found by the game: the class shadowed `Device::fbW_/fbH_` (renderer read 0, scene drew into a 1x1
  capture target); `clipDepthZeroToOne=false` (GL clip-z remap in the shaders, as Vulkan); buffers/textures
  are released instead of `Destroy()` (the open encoder may still use them).
- tools/webgpu/wgsl_corpus.py: `fix_samplers` (Tint applies `--sampler-mapping` only partly) and
  `drop_unused_bindings` (terrain 18 declared -> 12 used textures; WebGPU limit 16 per stage).
- tools/webgpu/record_misses.mjs: records the exact final GLSL of missing programs from the running page.
- engine/render/Renderer3D.cpp `mobileGlslBackend` and engine/view/game/GameTerrainRender.cpp `webTier`:
  WebGPU uses the web (GLES) tiers until W6.
- CMake: `AIVERSE_WEBGPU_PACK` mounts a pack at `/shaders.wgslpack` in game targets.

## Evidence (cloud container, headless Chromium WebGPU on SwiftShader, 2026-12-13)
- Game client `?gfx=webgpu&map=0&spectate` with a pack of 107 programs recorded from it (4.1 MB uncompressed):
  first map frame ~1.3 s after map load, `misses this run: 0`, no WebGPU validation errors; frame
  docs/evidence/webgpu-web/w2-match-webgpu.jpg shows terrain, buildings, units, shadows, trees, particles, UI.
- tools/webgpu/smoke.mjs PASS x3 (webgpu, fallback, webgl2) before the game fixes (W2 part 1 evidence).
- Full web build of the merged tree (main 8e548750 merged) with `AIVERSE_WEBGPU=ON -DCMAKE_COMPILE_WARNING_AS_ERROR=ON`
  (CI flag), no assertions: 924 steps, exit 0. Same build: smoke.mjs PASS x3; game `tools/web/smoke.mjs --ready
  "first menu frame"` on the default WebGL2 path cold 3.85 s, repeat 3.86 s, 0 errors; WebGPU match again 0 misses.
- wasm 14,581,614 B with WebGPU on (gzip 5.87 MB). Not comparable with the earlier 14,051,540 B WebGPU-off build,
  which predates 25+ main commits; an off/on pair from one tree is a W3 task.
- Mac gate r421 (coordinator) on W1+W2a: webgpu_wgsl_pack, VkGlslText on macOS, Android A05s Vulkan PASS.
- Not run: Mac quick gate on this stage (requested after landing), real-GPU browsers.

## Next
W3: generate the WGSL pack inside the normal build (corpus from a recorded run per template, or translate at
build time), put it into index.data, miss diagnostics in `?stats`. Then W4 compute in the browser.
