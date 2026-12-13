# MACRO tile capture on Adreno Vulkan — 2026-12-11

Branch: `fix/adreno-tile-capture`.

## Commit
- `6baf4c6f0d` MacroTileCapture/Composition/Feather compute shaders no longer
  prepend a second `#version` to Vulkan compute bodies that already carry one.
  Strict GLSL front ends (Galaxy A05s, Adreno 610) rejected the duplicate, so
  `macro_gpu_screen_vulkan` passed 13 GPU cases and then failed at tile
  capture. `tests/render/macro_gpu_screen_native.cpp` prints the failing stage.

## Evidence
- Mac build, `ctest -R '^macro_'` 20/20 PASS.
- Galaxy A05s: the failure and its cause were read from the device log; the
  on-device rerun after the fix is NOT RUN yet.

## Next
- Rerun `macro_gpu_screen_vulkan` on the A05s after integration.
