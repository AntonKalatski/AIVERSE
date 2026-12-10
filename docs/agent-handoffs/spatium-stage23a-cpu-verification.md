# SPATIUM stage 23A — CPU verification and native acceptance fixture

Task #341. Branch feature/aiv341_spatium. Previous handoff 875cf556.

## Delivered
- `tests/libraries/spatium_legacy_clip_envelope.cpp` (978b9f80): CPU property test of affine corner containment and conservative legacy homogeneous clip rejection, deterministic 20,000 random cases plus exact boundary, singular/mirrored/sheared and invalid transforms.
- `CMakeLists.txt` (7ceb4bd7, be95dc3d, 719145a3): register four isolated CPU fixtures (spatium_morton_snapshot_policy, spatium_morton_delta, spatium_morton_measured_route, spatium_legacy_clip_envelope) and opt-in strata_metal_spatium_parity under existing AIVERSE_STRATA_METAL_GPU_TESTS.
- `tests/render/strata_metal_parity.cpp` (9c161e00): include adaptive header for native compilation; add owned snapshot fixture: three separate slots in one frame, refusal of fourth request, logical acceleration budget, subsequent Reuse and comparison against CPU selection. Expected total readbacks now 23. Explicit test-only certification; production unchanged.

## Actual executed verification
Full checkout blocked: git ls-remote https://github.com/chromealex/AIVERSE.git returned 'Could not resolve host: github.com'. Reconstructed 11 exact source files from GitHub contents and verified their git hash-object SHA against API blob SHA. Headers:
- SpatialPredicates.h a8a1dc6bfd72f7e5a7932654caed812ef6fa343b
- GpuQueryTypes.h 621979dce917c5ed3c747e80f82aed7efd250eb4
- AffineWorldBounds.h e72cd6ab565359252cf9a2cf1cc9a133c4ff5774
- LegacyClipEnvelope.h 5bde643e40a41be9920652d119ec811e6ed681aa
- MortonSnapshotPolicy.h f7bdcb5b07620052240ee885fa9f8f8affcc3e55
- MortonSnapshotDelta.h 1df9ae20fd5887ee324bdfc1f6411d632aac924a
- MortonMeasuredRoute.h 33beb1504af059a10a737e3b44d55e4500291fe4
Fixtures (tests/libraries):
- spatium_morton_snapshot.cpp 85ef216469c32a1c6dd3025e77c7b01ba9e68f99
- spatium_morton_delta.cpp b47b69318155982e5b77d4fe0b56e0aa3f70f3af
- spatium_morton_measured_route.cpp 6d7a1546dd030c534e1e76d124da6024220efb37
- spatium_legacy_clip_envelope.cpp 2c64e4f08e42692f82a59c3f146d2c7bae5f3ccd
Each fixture compiled and ran with g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I.; each also compiled and ran with clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I. All 12 executions passed, zero sanitizer reports. Numerical fixture: 20000 visible=3928 rejected=16072 in all three runs. Snapshot policy: 5297 cases, 7 fence checks. Delta and timing policy fixtures returned zero in all runs.

## Limitations
Native header graph, root CMake configuration, actual Metal/Vulkan shaders, GPU fixture, adaptive timing bridge, full CTest and catalog/layer/feature checks NOT executed. Random CPU test covers limited coordinate ranges and a single instance per envelope; no GPU parity or performance claim. The new native fixture is authored, not compiled/run. No production switch or main merge. Skills and feature manifest pending.

## Next
Native Mac build of aiverse_strata_metal_parity with AIVERSE_BUILD_TESTS=ON and AIVERSE_STRATA_METAL_GPU_TESTS=ON on existing working native configuration, run ctest -R '^(spatium_morton_snapshot_policy|spatium_morton_delta|spatium_morton_measured_route|spatium_legacy_clip_envelope|strata_metal_spatium_parity)$' --output-on-failure after building targets. Add equivalent Vulkan owner fixture and adaptive scoped-timing tests, including budget/refusal/partial failure. Expand numerical coverage to large cancellation, mixed instance envelopes and backend FTZ. Update skills/catalog/manifest and reconcile main only after native evidence.
