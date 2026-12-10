# SPATIUM Stage 41 — HZB occlusion owned by SPATIUM

Branch `spatium-hzb` (based on main `65e91ac3bb`). Stage commit `88b7006d75`.

Why: SPATIUM is the single owner of spatial hashing, partitioning and culling algorithms. The renderer previously held two private copies of the Hi-Z algorithm (Metal in `GpuTwoPassOcclusion.h`, Vulkan in `GpuOcclusionVulkan.h`).

Changes:
- `engine/spatial/HzbOcclusion.h` (new): `HzbConvention` (`halving()` = full-res base, 2x2 levels, GL clip; `metalTiled()` = 4x4 base and levels, [0,w] clip, y flip), CPU `buildHzbPyramid` / `hzbBoxHidden`, shader generators `hzbHiddenGlsl/Msl` (caller supplies `HZB_DEPTH`, MSL `HZB_PARAMS`) and `hzbReduceTextureGlsl/Msl`.
- `engine/spatial/GpuHzbOcclusion.h` (new): portable storage-buffer pyramid build + box query (`planGpuHzb`, `GpuHzbOcclusion::build/query`).
- `engine/render/GpuTwoPassOcclusion.h`, `engine/render/GpuOcclusionVulkan.h`: shader text now generated from SPATIUM; texture binding and the early/late indirect partition unchanged. Generated `hidden`/reduction code was diffed against the previous literals: identical except names and an explicit non-finite bounds check (those inputs were already rejected).
- `tests/render/vulkan_two_pass_hiz.cpp`: uses the generator accessors.
- Docs: `docs/strata.md` ownership note, `skills/core/aiverse-spatial/SKILL.md` ownership section, both feature manifests.

Tests (Linux x64 container, gcc, warnings as errors):
- `spatium_hzb` (CPU reference properties, both conventions): PASS.
- `spatium_gpu_vulkan` (lavapipe) and `spatium_gpu_gles` (llvmpipe): GPU pyramid equals CPU bit for bit, box classification equals CPU for 4003 boxes, both conventions: PASS.
- `vulkan_two_pass_hiz`, `vulkan_lod_fade` (renderer path on lavapipe): PASS.
- Full build of `f1ec8abe79` (ninja, 533 steps): OK. Full CTest `-LE '^(GPU|METAL|Metal|MetalGPU)$'` under xvfb: 765/766 passed; only `aiverse_net_tests` failed (container has no IPv6, fails the same on main).

Not run: Metal compile and `strata_metal_two_pass_hiz` (no Mac), Mac quick gate, `tools/strata/metal-hiz-scene.py` image parity.
Next step: run `strata_metal_two_pass_hiz` and the Metal HZB A/B/A scene on a Mac; then audit other subsystems for private spatial hashing copies and move them under SPATIUM the same way.
