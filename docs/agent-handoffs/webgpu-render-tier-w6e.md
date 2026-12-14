# webgpu-render-tier W6e handoff (2026-12-14)

Branch `claude/project-thread-ewbez9`. Roadmap item `webgpu-render-tier` (target 4.2.0) stays `in-progress`.

## Stage
- W6e `cc7f8f79e6`: two-pass Hi-Z occlusion (`GpuTwoPassOcclusion`) on WebGPU with resident compute; R32F/RG32F
  storage textures on WebGPU; `Renderer3D::gpuOcclusionDebug()`; test page `webgpu-gi.html?prisma=1&occluded=N&hiz=0`.
  Devlog media `docs/devlog/media/2026-12-14-webgpu-render-tier/hiz-on.jpg` (`18013a5350`).

## Evidence (real runs)
- Headless Chromium, SwiftShader, `?gi=off&boxes=48&gpudraws=1&prisma=1&occluded=48`: 80 commands, 48 held early,
  48 culled late, 80 retests; `occluded=0`: 32 commands, 0 culled. Frame with hidden boxes and Hi-Z vs frame without
  them: max diff 0; vs Hi-Z off: max diff 1/255.
- Merged tree (origin/main merged in `2dd2f458c6`): `aiverse_vulkan_two_pass_hiz_tests` on lavapipe: both PASS lines;
  `aiverse_tests` 279892 checks, 0 failed.

## Not run
Mac/Metal, real-GPU browsers.

## Next
W6f VSM on WebGPU (user chose "now"): desktop texture tier (`?webgputier=desktop`), `Renderer3D::vsmBackend`.
