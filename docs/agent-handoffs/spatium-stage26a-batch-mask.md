# SPATIUM Stage 26A — shared batch mask

Task #341. Branch feature/aiv341_spatium. Previous handoff 5572274a. Stage26A implementation/doc HEAD b64d87b3. This handoff is recorded retrospectively during Stage26B.

## Delivered
- `StrataSpatialBatchMask.h` (152080c0) owns three fence-retained acceleration slots and one current staged source/view packet. Prepare one mask, consume individual exact original ordinals in any order; source, transform, pass and frame/fence must match. No production handles in Stage26A.
- `StrataGpuCulling.h/.cpp` (625985ad, 87eb0036), `StrataVulkanCullingShaders.h` (489874f8): private batch slice, native Metal/Vulkan verified-negative mask base ordinal in otherwise unused stateless temporal field; existing ABI size unchanged.
- `tests/render/strata_vulkan_kernel.cpp` (32f390e4): five-frame moving source/camera fixture, 20 diagnostic readbacks and invalid/stale ordinal/pass refusal. Uniform comment 4ca1ebe5; manifest/policy/docs/skill updated through b64d87b3.

## Verification and limits
GitHub contents operations succeeded. Native build, GPU acceptance and actual cost evidence were not reported as passing. One batch per owner/frame, bounded selector submissions, acceleration logical budget only. Stage26B supersedes diagnostic-only command exposure with an explicit separately gated production tier. No merge to main.
