# CI on main stable — stage 11 (2026-12-14)

- Stage commit: b5803a7a25ec597e6ddbbe9e5a0eb77b1e0979bd (branch claude/rt-serial-msvc-fx-1797222985)
- Windows MSVC Package (aiversebuild) failed on main 62647a3c in engine/fx/SpectraGpuShaders.h: the three
  Metal sources sat in `#if !AIVERSE_MSL_SOURCE_KEPT` / `#else` raw-string blocks and MSVC mis-scans the
  `#` lines inside the MSL text of the skipped group (packaged builds set AIVERSE_STRIP_FOREIGN_SHADERS=1).
  Converted to `AIVERSE_MSL_SOURCE(R"MSL(...)MSL")` (engine/gfx/MetalShaderSource.h).
- Evidence (g++, strlen of kMetal / kCompactAllocationMetal / kProceduralBillboardMetal): default 35513/1460/1799;
  -DAIVERSE_STRIP_FOREIGN_SHADERS=1 0/0/0; -D__EMSCRIPTEN__ 0/0/0.
- CMakeLists.txt: RT vulkan tests (lavapipe) RUN_SERIAL, AIVERSE_VK_GPU_WAIT_SECONDS=900, TIMEOUT 3600
  (rt_reflections_vulkan ran 478 s and passed the 300 s fence bound on Linux x64 gcc/clang).
- Not run: MSVC build itself, Linux CI ctest (next main CI run verifies both).
- Next: confirm Windows Package, Linux rt_reflections_vulkan and the determinism job on the next main CI run.
