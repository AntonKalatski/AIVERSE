# webgpu-web — W0 handoff (translator spike)

Branch: claude/project-thread-s1a6d5 (base main f4b9c000). Stage commit: see `git log` for "webgpu-web W0".
Owner: render (engine/gfx). Plan: docs/webgpu.md.

## What landed on the branch
- engine/gfx/vulkan/VkShaderCompiler.cpp: `AIVERSE_SHADER_CORPUS_DIR` dump of every final GLSL program + SPIR-V
  (graphics after link/mapIO, compute, ray-query). Off unless the variable is set.
- tools/webgpu/glsl_webgpu_spv.cpp + CMake target `aiverse_glsl_webgpu_spv` (host only, links aiverse_glslang,
  built with tests, EXCLUDE_FROM_ALL otherwise): WebGPU prelude + rewrites (isnan/isinf, extended integer ops,
  memory barriers, writeonly buffers, push constants -> std430 storage at group 3, +Inf literal).
- tools/webgpu/wgsl_corpus.py (Tint driver, report.json), tools/webgpu/validate_wgsl.mjs (Chromium WebGPU verdict,
  restarts the browser after device loss, --resume, --timeout, --module-only).
- tests/webgpu/check_webgpu_prepare.py + fixture, CTest `webgpu_glsl_prepare` (CPU only).
- docs/webgpu.md (design, tools, W0 numbers, reproduce steps).

## Evidence (real runs, cloud container, 2026-12-12/13)
- Linux clang Release build with AIVERSE_VULKAN=ON, AIVERSE_BUILD_TESTS=ON; `ctest -R "vulkan|subsurface_frame|terraweave_linux_forest"`
  on Mesa lavapipe: 34/39 passed; failures unrelated to this change and not built/skipped in this tree
  (rt_vulkan_accel, spectrafx_vulkan_allocator, studio_vulkan_panel not built; markup_opaque_vulkan skipped;
  rt_deform_visibility_vulkan aborted; sun_vsm_renderer_casters_vulkan failed on lavapipe).
- AiverseGame --map 0 --spectate, AIVERSE_GFX=vulkan, Xvfb, 180 s: corpus total 590 programs
  (152 vert, 231 frag, 202 comp, 5 ray-query).
- Tint: Dawn main (github.com/google/dawn, shallow, deps from GitHub mirrors), target `tint` only, SPIR-V reader + WGSL writer.
- Translation: 583/585 non-RQ programs. Browser WGSL validation 583/583; SwiftShader compute pipeline creation 573/583
  (10 largest kernels: time/memory limit of the software adapter, WGSL valid).
- Not translatable by design: 1 bindless (SPV_EXT_descriptor_indexing), 1 buffer_reference (SPV_KHR_physical_storage_buffer),
  5 ray-query. All have existing fallbacks on GLES/WebGL2.
- `ctest -R webgpu_glsl_prepare`: passed; the same check fails on the raw (unprepared) fixture, listing all 9 rejected constructs.
- emdawnwebgpu port: Emscripten 6.0.13 `--use-port=emdawnwebgpu` downloads the package from GitHub releases and a
  hello-adapter wasm gets an adapter in headless Chromium (backend WebGPU, vendor google).

## Gate
W0 gate (>= 90 % translate without body edits) passed: 99.7 % through Tint, 100 % of graphics shaders.

## Not run
Mac quick gate (needed before main), real-GPU pipeline creation for the 10 large kernels (W4, via coordinator).

## Next
W1: Backend::WebGPU, engine/gfx/webgpu/ skeleton on emdawnwebgpu, shell.html probe + `?gfx=`, fallback on a fresh
canvas, clear-colour frame in Chromium on WebGPU and the same build on WebGL2 without navigator.gpu; measure wasm growth.
