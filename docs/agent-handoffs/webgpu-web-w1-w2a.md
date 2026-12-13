# webgpu-web — W1 + W2 part 1 handoff (backend skeleton, fallback, first drawing)

Branch: claude/project-thread-s1a6d5. Stage commits: 3570a218 (W1), 91ad5330 (W2 part 1); this handoff and docs
follow in the next commit. Owner: render (engine/gfx). Plan and details: docs/webgpu.md (sections W1, W2).

## What landed on the branch
- `Backend::WebGPU` (end of the enum); profile name "WebGPU", telemetry "webgpu".
- engine/gfx/webgpu/GfxWebGPU.cpp + WebGPU.h: async device request, buffers, 2D textures (compressed too),
  screen and offscreen passes, MRT, pipelines from the WGSL pack, uniform ring, samplers, flipped present, capture.
- engine/gfx/webgpu/WgslPack.h: pack reader + WGSL binding parser (CPU CTest `webgpu_wgsl_pack`).
- engine/gfx/vulkan/VkGlslText.{h,cpp}: text half of the Vulkan GLSL translation, moved verbatim, shared with web.
- engine/platform/web/PlatformWeb.cpp + GraphicsSettings.h: `?gfx=` / game.json choice, WebGPU request before the
  loop, WebGL2 fallback on a cloned canvas, device-loss restart. Default stays WebGL2 (W5 flips it).
- CMake: `AIVERSE_WEBGPU` (web, default OFF), `aiverse_webgpu_smoke` (+ `AIVERSE_WEBGPU_SMOKE_PACK`),
  `aiverse_webgpu_smoke_corpus` (host), `aiverse_wgsl_pack_test`.
- Tools: `aiverse_glsl_webgpu_spv pair`, clip-y flip in the prepare step, `wgsl_corpus.py` pairs, `wgsl_pack.py`,
  `tools/webgpu/smoke.mjs` (3 cases, device readback + screenshot).

## Evidence (real runs, cloud container, 2026-12-13)
- `node tools/webgpu/smoke.mjs --dir $WEB_BUILD`: PASS webgpu, PASS fallback (navigator.gpu hidden), PASS webgl2;
  all three readbacks and screenshots TL 64,191,0 TR 191,191,0 BL 64,64,0 BR 191,64,0 (SwiftShader WebGPU).
- Headless Chromium needs `--use-gl=angle --use-angle=vulkan --disable-features=SkiaGraphite`, otherwise
  mapAsync fails after the first canvas present (reproduced in plain JS; smoke.mjs sets the flags).
- Size (smoke app, W1 code): wasm 480,026 -> 513,174 B (+33 KB, +13 KB gzip), js +39 KB (+9 KB gzip).
- Game client web build with `AIVERSE_WEBGPU=OFF` (default skirmish template): `tools/web/smoke.mjs --ready
  'first menu frame'` cold 3.85 s, repeat 3.83 s, 0 errors; menu renders on WebGL2.
- Native (Linux clang, lavapipe): ctest webgpu_glsl_prepare, webgpu_wgsl_pack, vulkan_two_pass_hiz,
  compute_gpu_vulkan passed after the VkGlslText move.
- Not run: Mac quick gate (requested via coordinator after landing), real-GPU browsers.

## Next
W2 part 2: mip generation, cube/array/3D textures and views, texture/buffer readbacks, record a game corpus
(`AIVERSE_VK_NO_USCALED=1`), run the client with `?gfx=webgpu` and a pack. Then W3 (pack in index.data).
