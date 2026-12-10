# SPATIUM — stage 5 wide BVH CPU/GPU
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 98e067b3b4a35c66d3f92758e5e08bf197b75ee9.
Implementation and native fixture tip: 4a4868cb0e8f138616acf102a4d70f6288294536.
Code, catalog, skills, tests and manifest tip before this handoff: aaa4761937de1953405bc775d7de9f52d563e808.

## Implemented
- libraries/include/aiverselib/algorithms/Bvh.h: shared BvhEntry<N,Id>, Bvh<N,Id,Width> for 2/4/8 children, balanced deterministic partitions, full and sparse refit, stable sorted exact AABB results. Existing binary API defaults preserved at source level; node layout and template type ABI changed and require rebuild. CPU traversal is scalar, not SIMD/SoA yet.
- AdaptiveSpatial.h: Bvh4 and Bvh8 backends with build/query/batch/update, preferredBvhWidth opt-in for Auto. Binary remains default until measured selection evidence. Existing integer bounds semantics preserved.
- engine/spatial/GpuWideBvhTypes.h: CPU-cooked wide forest from existing sparse-grid leaf blocks; one immutable entry per original input, root directory and monotonic escape links, <=64 leaf blocks and <=127 traversal nodes per root. Conservative union bounds and invalid-input bypass. Uncompressed float packet.
- engine/spatial/GpuWideBvhQuery.h: actual Metal/MSL, Vulkan and GLES3.1 GLSL compute. One logical thread per independent root, bounded stackless traversal; compact original input indices in device memory; four storage buffers and existing counter ABI. Malformed visited links/ranges set invalidPacket. Trusted packet and caller-owned fence lifetime remain mandatory; consumer must discard flagged output and use conservative fallback. Range checks are not a full topology certificate. GPU build/refit and native execution still pending.
- tests/libraries/spatium_wide_bvh.cpp: BVH2/4/8 parity, refit, 2D/3D, GPU packet structure and CPU traversal parity. Registered aiverse_spatium_wide_tests / spatium_wide_bvh_parity.
- tests/render/spatium_gpu_wide_fixture.h and spatium_gpu_fixture.h: extends Metal/Vulkan/GLES native acceptance with widths 4/8, AABB/frustum, malformed root and empty reset, counters and output set parity.
- Spatial package 0.6.0; both skills, feature manifest and API policy updated. No existing engine consumer switched.

## Actual verification
Full checkout remains unavailable (git ls-remote DNS failed). Reconstructed exact headers in isolated test directory and verified git blob hashes:
- Bvh.h f155a71a76c22cec9e74134e1de93c97cd88016b
- Spatial.h 78d9a684ddb68682efcc667cc7f36af2b6ce7696
- GpuWideBvhTypes.h 59052fe135ed603c8892246d6e7413bcdd27f198
- GpuGridTypes.h dbaf4dc5ebebf3eca79d2265529e9685d7bf9228
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808

Compiled and ran separate isolated wide_integer_probe.cpp and wide_packet_probe.cpp with GCC and Clang, C++20, -Wall -Wextra -Werror -pedantic (GCC integer probe also -Wno-misleading-indentation for pre-existing compact Spatial.h formatting). Both compilers returned 0 for both probes:
- 2D and 3D integer BVH: 4097 entries, 150 queries each before/after sparse refit, exact parity with flat reference. BVH2/4/8 node counts 1025/854/587; two-object refit visits 11/7/5; no-op update visits 0.
- GPU packet CPU traversal BVH4: 2182 entries, 33 roots, 2762 nodes including directory, 66 queries, min tested 5, max visited tree nodes 125.
- GPU packet CPU traversal BVH8: same inputs/roots/queries, 2376 nodes, min tested 5, max visited tree nodes 175.
- Exact result parity and unique entry coverage, valid fanout/escape/containment for tested packets.

These are isolated header probes, not full checked-in fixture execution or committed-tree test evidence. Node counts are not memory or time measurements; wider nodes may have different bytes per node and visit counts. NOT RUN: full AdaptiveSpatial CTest fixture, shader compilation, native RHI, actual GPU dispatch/readback, feature checker, layer/catalog checks, Mac quick gate and performance benchmarks. No production migration or merge.

## Next
1. Add conservative quantized/ compressed wide BVH node format (outward rounding, degenerate/extreme extent coverage, float fallback), CPU SIMD-friendly SoA layout and GPU decode/traversal. Compare exact candidate sets against existing uncompressed paths.
2. GPU-native Morton build/refit and grid construction, GPU-safe overflow/fallback; use measured CPU/GPU costs for automatic selection.
3. Establish canonical engine-owned generic CPU primitives, migrate all existing first-party spatial queries by typed semantics and parity gates; keep deterministic authority on CPU and native hardware acceleration as appropriate backends. Remove redundant implementations only after full acceptance.
