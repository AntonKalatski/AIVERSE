# SPATIUM Stage 25A — Vulkan verified-negative mask diagnostic

Task #341. Branch feature/aiv341_spatium. Previous handoff e806ae1a.

## Delivered
- `StrataVulkanCullingShaders.h` (1f4de512): separate verified-negative variant of the existing selector. On zero status and negative candidate, evaluate bounded primitive root list using the current object-to-clip matrix, resident flag, finite ordered bounds, exact legacy projected-error/refinement condition and homogeneous clip predicate. Skip only when all roots would be terminal and rejected. Otherwise fall through to ordinary traversal. Legacy refines before frustum rejection; root outside alone is not sufficient. Limit 64 roots, larger lists fall through. Nonzero mask status remains fail-open. No change to ordinary unfiltered traversal.
- `StrataSpatialPrefilter.h` (b03ce446), `StrataGpuCulling.h/.cpp` (b50cb2f6, 16f4177d), `StrataSpatialSnapshotGpu.h` (4887bcd0): explicit verifyNegativeMask opt-in for Vulkan diagnostic dispatch, separate pipeline lifecycle, owner configuration. Default false. Metal rejects this opt-in. Diagnostic result still hides indirect buffer; production validator unchanged and rejects spatial receipts.
- `tests/render/strata_vulkan_kernel.cpp` (1861fa33, 56e1fd14): shader compiler contract includes guarded variant. Native fault-injection case uses deliberately incorrect world bounds (test only) to produce a negative mask for visible legacy geometry, compares mask readback and selected ranges against CPU oracle. Second case moves actual geometry outside and expects no selected ranges. Both cases retain fence and release resources after completed readbacks. Authored, not executed.
- Feature manifest, STRATA docs and skill updated (9580e380, fc2a4409, b5a45c48).

## Actual verification
GitHub contents operations succeeded; reviewed shader source and host API integration. No checkout, compilation, GLSL/SPIR-V compilation, CTest, native Vulkan readback or GPU measurement performed in this increment. Expected fixture results are not observed PASS results. Previous CPU test reports do not validate this new shader. Catalog generate/check/list not run.

## Limitations and next
This is not a production indirect path or a general backend certificate. The guard deliberately falls through for refining roots, so it may provide little or no speedup; the existing examined counter excludes root verification work. Requires valid immutable metadata and ordinary buffer/owner contracts. No Metal guarded variant yet. Next build and execute strict Vulkan owner fixture, add hierarchical refinement/camera boundary and invalid-mask-status regression, introduce a production-specific checked command receipt and guarded indirect readback acceptance without weakening the existing production validator. Keep native raster parity and actual measured cost gates before activation. No merge to main.
