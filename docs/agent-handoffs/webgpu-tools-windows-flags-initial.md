# WGSL pack recording and the WebGPU smoke test work on Windows

Base: main at 0b01ff9f28. Branch `fix/webgpu-record-windows`, code commit 1489cff9cd.

## Problem

`tools/webgpu/record_misses.mjs` and `tools/webgpu/smoke.mjs` launch headless Chromium with `--use-gl=angle --use-angle=vulkan` (needed on Linux, see docs/webgpu.md). On Windows these flags leave `navigator.gpu.requestAdapter()` null, so the page falls back to WebGL2: `record_pack.sh` records no program and `--play 1` reports `settled: webgl2`. Forcing ANGLE on D3D11 is not enough either: Playwright's Chromium ships without `dxil.dll`, so Dawn's D3D12 backend fails `requestDevice()` unless it compiles with FXC.

## Change

- New `tools/webgpu/chrome_flags.mjs`: `chromeFlags(platform, extra)` returns the shared flags plus `--use-angle=d3d11 --disable-dawn-features=use_dxc` on Windows or `--use-angle=vulkan` elsewhere; `--chrome` extras are appended as before.
- `record_misses.mjs` and `smoke.mjs` use it. Linux and macOS flags are unchanged.
- docs/webgpu.md notes the Windows flags.
- New CTest `webgpu_chrome_flags` (node, no browser).

## Verification

- `node tests/web/webgpu_chrome_flags_test.mjs`: passes.
- `record_misses.mjs --play 1 --gfx default --query '&map=0&spectate'` on a WebGPU web build (Windows 11, NVIDIA RTX 4080, Node, Playwright Chromium), without `--chrome`:
  - main: `no WebGPU adapter ... (requestAdapter returned null); using WebGL2`, `settled: webgl2`;
  - this branch: `[gfx] WebGPU nvidia lovelace`, `WGSL pack 70 programs`, `settled: webgpu`.
- With these flags a whole `MOBILE=1` pack was recorded on Windows (70 programs). FXC logged `compile failed with error: E_FAIL` for a few programs in headless runs; the pack and the page were unaffected.

## Not run

- `smoke.mjs` (needs the webgpu-smoke build).
- `record_pack.sh` end to end on Windows with this branch alone: it also calls `python3`, which on Windows may be the Store stub.
- macOS, Linux, the Mac quick gate.

## Next step

Review and squash into main.
