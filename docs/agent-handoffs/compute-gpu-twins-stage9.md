# compute-gpu-twins — Stage 9 handoff (GPU cloth CPU parity)

Owner: cloth (tests only; no cloth engine code changed). Branch `claude/project-thread-5ds60o`.

- `tests/cloth/gpu_parity_fixture.h` + `tests/cloth/gpu_parity_metal.mm`, CTest `cloth_gpu_parity_metal`
  (engine/cloth/CMakeLists.txt; needs `AIVERSE_ENABLE_CLOTH=ON` and `AIVERSE_SPATIUM_METAL_GPU_TESTS=ON` passed on the
  configure command line, because the Metal option is declared after the cloth subdirectory).
- The CPU reference is the unchanged CPU solver on a grid whose edge list is in the GPU colour order (`ColoredGrid`),
  as the existing demo `--verify-gpu` does; three scenarios (wind, capsule drape, dense 48x48 floor/sphere contact),
  sleep off. Tolerance: max 2 mm, RMS 0.5 mm per particle, stretch within 0.01; negative check (one GPU frame at
  1.5 dt) must fail it. Prior Metal demo validation measured 0.105 mm (16x16) and 0.761 mm (71x71, 8 iterations).
- Docs: docs/cloth.md "Сверка GPU с CPU (CTest)", docs/compute-gpu.md "Cloth parity".

Finding: `GpuSolver` executes only on Metal. Its GLSL 430 variant is rejected by the Vulkan backend (`#version` is
supplied by the backend; 12 buffers + RGBA32F image do not fit the Vulkan/GLES compute layouts) and by GLES
(8-buffer cap, RGBA16F-only image output). The fixture prints SKIP (77) there; the Linux runners were tried on
lavapipe/llvmpipe and removed. Porting GPU cloth to Vulkan / GLES is a separate item (coordinator: not now).

Tests (real): `aiverse_cloth_gpu_tests` and `aiverse_cloth_tests` PASS on Linux (unchanged); fixture syntax-checked.
NOT RUN: `cloth_gpu_parity_metal` (Mac gate; tolerance is still to be confirmed there), Android.

Next: audit complete. Mac gate for stages 1-9 via coordinator.
