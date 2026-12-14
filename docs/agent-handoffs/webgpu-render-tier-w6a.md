# Handoff: webgpu-render-tier W6a (resident compute, GPU fences, compute GI on WebGPU)

- Stage commit: 44ef173292 on branch claude/project-thread-ewbez9 (not in main: main frozen until the v4.1.0 tag).
- Roadmap: docs/devlog/systems.json `webgpu-render-tier` -> in-progress (target 4.2.0).

## What changed
- engine/gfx/Gfx.h: `supportsResidentCompute()` (default = supportsCompute()).
- engine/gfx/webgpu/GfxWebGPU.cpp: resident compute true while the device lives; storage-uniform / push-constant /
  geometry-read admission use it; `gpuSubmissionFence`/`gpuCompletedFence` (OnSubmittedWorkDone per frame);
  `readTextureAsync` (2D uncompressed colour mip).
- engine/render/GiGpuSmallScene.h: `backendSupported()` admits WebGPU; Vulkan-ABI storage image binding on WebGPU.
- engine/render/GiGpuVulkanShaders.h: kernel body kept when AIVERSE_WITH_WEBGPU; CMakeLists.txt sets that define on
  aiverse_engine as well (same headers in every target of a WebGPU web build).
- engine/render/GiDynamicProbeTexture.h: storage atlas admitted with resident compute.
- engine/render/DynamicGiHost.h: no blocking wait on WebGPU; deferred geometry/light/environment publication.
- tests/render/compute_gpu_gi_fixture.h (new, family `gi`), tests/render/compute_gpu_fixture.h,
  tests/webgpu/compute_gpu_web.cpp (`gi` family, `?log=1`).
- docs/webgpu.md "W6a result".

## Evidence (real runs, cloud container)
- `aiverse_compute_gpu_vulkan` (Linux Debug, lavapipe): COMPUTE GPU twins PASS; gi: 24 probes, 48 samples,
  14 triangles, peak 0.659573, max error 0.000431478 (0.065 % of peak).
- Pack: corpus recorded by that run (AIVERSE_SHADER_CORPUS_DIR), wgsl_corpus.py 104/104 Tint OK, wgsl_pack.py
  104 compute modules (584 KB).
- `compute-gpu-web.html?only=gi,noise,destruction` (Release, AIVERSE_WEBGPU=ON, headless Chromium WebGPU on
  SwiftShader): TWINS 3/3 passed; `?only=gi&log=1`: max error 0.000172377 (0.026 % of peak).
- CTest lighting_gpu_bridge, lighting_gi_cascades, lighting_gi_scrolling, gi_dynamic_probe_texture,
  gi_gpu_bvh_validation: 5/5 passed. Linux Debug aiverse_client builds. check_numeric_mode ok; site check 0 errors.
- Not run: Mac (Metal) run of the gi family, Chrome on a real GPU, full CTest, the other 18 web families after this
  change (W4 numbers stand; supportsCompute semantics unchanged).

## Next
- W6b: a web host drawing the GPU GI overlay on WebGPU (renderbench web needs -pthread tree + content), async in-game
  twins; W6c: shadows / GPU culling tiers (Renderer3D::mobileGlslBackend still returns true for WebGPU).
