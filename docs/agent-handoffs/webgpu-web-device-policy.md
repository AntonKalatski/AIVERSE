# WebGPU web: device policy, WebGL2 on Adreno 6xx and older (2026-12-13)

A05s measurement (main 64788d8b, Chrome 158, Adreno 6xx, 2.11 Mpx), mushrooms match:
- WebGPU direct: 35.8 fps, GPU 23.7-24.8 ms per frame, almost all in the screen pass.
- WebGPU with the old blit and depth store: 34.5 fps.
- WebGL2: 59.9 fps.
Present and depth traffic are not the cause. The coordinator asked for WebGL2 by default on this GPU class.

Changes:
- `engine/platform/GraphicsSettings.h`: `webGPUAutoPrefersWebGL2(vendor, arch, desc)` (Adreno 6xx and older;
  Adreno 7xx+ and X1 are excluded) and `webGPUAskedExplicitly`.
- `engine/gfx/webgpu/WebGPU.h` / `GfxWebGPU.cpp`: `requestWebGPUDevice(..., adapterFilter)` declines the adapter
  and passes the reason to the caller.
- `engine/platform/web/PlatformWeb.cpp`: the filter is passed only for the auto choice.
- Tests in `tests/tests_gameplay_kits.cpp` graphics_setting. Docs: docs/webgpu.md "Device policy".

Evidence:
- `aiverse_tests graphics_setting`: 29 checks, 0 failed.
- Web build with -DCMAKE_COMPILE_WARNING_AS_ERROR=ON: 0 warnings.
- Headless Chromium with GPUAdapter.info spoofed to qualcomm/adreno-6xx:
  - auto -> "declined ... using WebGL2";
  - ?gfx=webgpu -> WebGPU;
  - unspoofed adapter -> settled webgpu.

Open: real A05s check of the auto default. The cheap cause of the fragment-path slowdown is not found; see 4.2
webgpu-render-tier.
