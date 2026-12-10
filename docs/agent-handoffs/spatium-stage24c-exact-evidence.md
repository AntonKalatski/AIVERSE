# SPATIUM Stage 24C — exact diagnostic evidence and production guard

Task #341. Branch feature/aiv341_spatium. Previous handoff cb279b93.

## Delivered
- `StrataSpatialParity.h` (d318317c): compare complete selector config and ordered instance fields, including exact float transform/projection bytes, without comparing struct padding.
- `StrataSpatialAdaptive.h` (fa91c9b6, abe230df): retain one private completed matching A/B observation with owner/device/asset/metadata identity, source epochs, geometry and material revisions, pooled first index, full pass and original instance list, actual maintenance route, frame and fence. `hasExactParity` verifies current live inputs, fence completion and at most 128-frame age. Ordinary adaptive diagnostics require both independent host acceptance and matching private evidence; predicted route must match observed maintenance. New probe, invalidation/shutdown and failed spatial attempt revoke evidence. Pending probe material revision changes expire. No production authorization.
- `StrataVulkanIndirectContract.cpp` (6a5d1890): existing production validator explicitly rejects spatial diagnostic receipt flags or non-Refused maintenance even if indirect handle is present. Ordinary indirect route unchanged.
- `tests/render/strata_render_routing.cpp` (e8bd26ac), `tests/render/strata_vulkan_kernel.cpp` (e76042de): authored regression assertions for indirect refusal and exact-evidence acceptance/rejection on camera, threshold, roster order, transform, source epoch and material revision changes.
- Feature manifest, STRATA docs and skill updated (f717e980, e3538db9, 272b618e).

## Actual verification
GitHub contents operations succeeded. Source contracts inspected and manifest parsed. No native checkout, compilation, CTest, GPU readback, performance measurement or catalog generate/check/list run in this increment. New assertions are expected outcomes, not observed passes.

## Limitations and next
One exact diagnostic observation, not a general backend certificate or proof of arbitrary prior BVH maintenance history. Dynamic cameras/transforms can invalidate evidence each frame, and the next predicted maintenance route can differ from the observed route, causing conservative fallback. No automatic probe scheduling or production rendering integration. Existing production indirect validator remains intentionally closed to spatial diagnostic receipts. Next prioritize native builds, CPU and real Metal/Vulkan parity including malformed/partial failure cases, then design a production-specific GPU safety/indirect ownership contract and calibrated routing. No merge to main.
