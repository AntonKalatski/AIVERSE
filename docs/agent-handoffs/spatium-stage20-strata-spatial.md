# SPATIUM — stage 20 STRATA diagnostic GPU spatial prefilter

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 84eb8210ce4828b5844f12b063a53b6a3e8e5695.
GPU mask/prefilter implementation: 495884bbd2221702d6f2f2a71cfe5daf80d416c1.
STRATA selector integration: 424a10bee13476b6a82c734189f42b1cba9f3aed.
Code, fixtures, skills and manifest tip before this handoff: 946412e1e360dd9e8a3cfcf204382c1de344d672.

## Delivered
- engine/spatial/GpuCandidateMaskTypes.h and GpuCandidateMask.h: shared compact ordinal list to count+1 word GPU mask. Word zero is fail-open status, remaining words original ordinal membership. Ordered clear and atomic mark compute passes check invalidPacket, produced count, invalidBounds count, out-of-range and duplicate ordinals. Invalid mask retains all instances. CPU oracle additionally checks supplied span length. Shape validation is not completeness/geometry proof.
- engine/render/StrataSpatialPrefilter.h: explicit borrowed SpatialDiagnosticInput and StrataSpatialPrefilter compose GPU Morton forest build, existing Wide BVH8 query, and mask. Count 1..4096, metadata/frame/revision match, supported GPU, separate handles, checked required logical payload and build-work budgets. Required logical bytes are not peak allocation; caller owns actual resource budget and exclusive last-consumer leases.
- engine/render/StrataGpuCulling.h/.cpp and StrataVulkanCullingShaders.h: dispatchSpatialDiagnostic and separate Metal/Vulkan shader variants read mask at binding 7 before cluster traversal; original instance dispatch extent, metadata, transforms, LOD and selector output retained. Stateless frustum-only, no temporal/caster/bounded-raster/fallback route; ordinary dispatch remains unchanged. Filtered slots consumed before any partial filtered encoding and protected by submission fences. Checked uploads; refusal returns no filtered receipt. No indirect command handle exposed, even though Vulkan uses existing internal indirect/safety passes.
- Caller certification is mandatory: exact same source ordinal identity, conservative world AABBs covering ALL selectable clusters/fallbacks and numerical guard relative to legacy object-to-clip evaluation, conservative inward frustum matching legacy [-w,w], complete valid resident metadata. Skipping traversal also skips inner metadata/residency validation. A false certificate can omit geometry. No automatic producer/certifier, live GeometryScene route, temporal reuse, renderer authority or production activation. External resources leased through last consumer even on refusal; no CPU readback needed by pipeline.
- tests/libraries/spatium_candidate_mask.cpp and CMake target aiverse_spatium_candidate_mask_tests / spatium_candidate_mask_parity, native Metal fixture extended with visible/offscreen instances, uncertified refusal, full CPU selection parity, expected mask and examined node count. Vulkan spatial variant included in existing SPIR-V compile gate. Native fixtures not run.
- Feature policy, both spatial skills, STRATA skill, migration ledger and feature manifest updated. CPU package remains 0.15.0.

## Actual verification
Reconstructed four exact checked-in CPU sources, verified git hash-object equality:
- engine/spatial/GpuCandidateMaskTypes.h 961eaae18117f24b4101aa345c3d17dea1fcd1ab
- engine/spatial/GpuQueryTypes.h 621979dce917c5ed3c747e80f82aed7efd250eb4
- engine/spatial/SpatialPredicates.h a8a1dc6bfd72f7e5a7932654caed812ef6fa343b
- tests/libraries/spatium_candidate_mask.cpp 9f77b21402e438e68fadb373c272356abe4a6edc

Compiled and ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_candidate_mask.cpp; clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I. on the same fixture. All three returned zero:
`SPATIUM candidate mask CPU parity PASS cases=265 ordinals=201969`.
No sanitizer report. Includes empty/full/sparse lists, shuffled ordinals, counter overflow, invalid packet, inconsistent counts, truncated CPU span, invalid IDs and duplicates.

Direct isolated GLES compute probe (Python ctypes EGL surfaceless, OpenGL ES 3.2 Mesa 25.0.7-2, llvmpipe LLVM 19.1.7 256 bits): exact mark shader exported by fixture --glsl, with existing reset GLSL body adapted to ES version/precision. Compiled and linked both. Dispatched reset then mark over seven sizes from 1 to 4096; initialized mask to nonzero sentinel, exercised valid lists and malformed counters/IDs/duplicates, read status and membership. All valid masks and invalid-status expectations matched:
`SPATIUM candidate mask software GLES parity PASS cases=258 ordinals=196654`.
For invalid lists, membership is intentionally unspecified and consumer uses fail-open status. Direct probe is not checked in; fixture exports mark source. No full Morton/STRATA chain executed this stage, no native RHI/MSL/Vulkan acceptance.

## Blockers / limitations
git ls-remote still failed DNS resolution of github.com. Full checkout, native STRATA consumer compilation, Metal end-to-end fixture, Vulkan spatial variant compile, full CTest, graphics/depth/multiview parity, physical GPU timings, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. Main advanced independently: at manifest tip branch was 268 ahead and 34 behind; reconcile before integration. No force push or main merge. Builds Morton forest every explicit call and adds query/mask dispatches; no measured latency benefit. Diagnostic route requires a trusted owner certificate and is not automatically used by GeometryScene.

## Next
1. Add actual owner-certified conservative instance bounds/frustum producer and revision/lease receipts; native Metal/Vulkan end-to-end parity and performance measurements. Reuse/refit Morton across frames only with immutable ordinal/topology contract, integrate measured routing with safe ordinary fallback after acceptance.
2. Continue remaining renderer scene predicates, conservative clipmap, LumaWeave, VFX, AI/network/picking and specialized terrain/water queries. Do not duplicate existing hardware acceleration or draw authority.
3. Reconcile main and run full native gates before merge.
