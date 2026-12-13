# webgpu-web — initial handoff

Owner: render (engine/gfx). Target release 4.1.0, roadmap `render/webgpu-web` (in-progress).
Branch: claude/project-thread-s1a6d5 (base main f4b9c000).

Goal: a fifth RHI backend `GfxWebGPU` for the Emscripten build, chosen at startup, with a WebGL2
(GLES3) fallback where `navigator.gpu`/adapter/device is missing or fails before the first frame.
GPU twins (compute) must run in the browser.

Plan (stages W0–W7, details in the plan document shared in the project thread):
- W0 translator spike: host-only glslang + Tint, translate the whole shader corpus
  (132 compute bodies + recorded graphics bodies) GLSL -> SPIR-V -> WGSL; gate >= 90 % pass.
- W1 skeleton: emdawnwebgpu port, Backend::WebGPU, engine/gfx/webgpu/, shell.html selection + fallback, `?gfx=`.
- W2 drawing: resources, pipelines, passes, per-draw uniform ring, render targets, capture.
- W3 WGSL shader pack in index.data keyed by final-GLSL hash; miss diagnostics; dev Worker translator.
- W4 compute layouts, storage textures, indirect, mapAsync; compute/bake twin tests in headless Chromium.
- W5 timestamp queries, Compute Profiler on web; Auto picks WebGPU; Mac/phone checks via coordinator.
- W6 compute GI / shadows / GPU culling enabled on WebGPU.
- W7 Studio build setting, MCP, skill, docs/webgpu.md, devlog, roadmap done.

Facts checked (2026-12-12): headless Chromium in the cloud container exposes WebGPU on SwiftShader
(flags --enable-unsafe-webgpu --enable-features=Vulkan,WebGPU, served from localhost) with
timestamp-query, subgroups, maxStorageBuffersPerShaderStage=10.

Tests: NOT RUN (planning only).
Risks: WGSL translation coverage; StorageUniforms layouts with > 10 storage buffers; wasm size.
Next: W0.
