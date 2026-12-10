# SPATIUM — stage 4 multi-resolution CPU/GPU grid
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: f1fca8e00e046698cb36d85a090faa49ab627275.
Implementation/native fixture tip: 2035275caa7c9531c406a4c67104475d7dcb5975.
Code, catalog, skill and manifest tip before this handoff: 65ea62f58aadea459e8cea6eacb994970925d1cf.

## Implemented
- libraries/include/aiverselib/algorithms/HierarchicalSpatial.h: sparse multi-resolution integer hash grid using existing SpatialHash per level; doubling cell sizes, one level per ID, overflow fallback, incremental level migration, exact sorted results.
- AdaptiveSpatial.h: explicit HierarchicalGrid backend, gridLevels config, opt-in Auto selection when localQueries and preferHierarchicalGrid are set. Default Auto policy unchanged pending comparative benchmarks. Existing IDs update without full rebuild. Structural facade membership changes still rebuild; standalone multi-grid supports upsert/erase.
- engine/spatial/GpuGridTypes.h: CPU-cooked sparse directory with one entry per input, original indices, level/cell grouping, maximum 64 entries per block, exact union bounds, invalid-bounds bypass, conservative coarse frustum margin.
- engine/spatial/GpuGridQuery.h: actual Metal/MSL, Vulkan and GLES3.1 portable GLSL compute. One logical thread per block; reject block then test surviving entries, compact original input indices using GPU atomics. Four storage buffers; no required production readback. Counters reserved0=invalidPacket, reserved1=testedEntries. Packet must be trusted, immutable and retained by caller through last consumer fence. Invalid packet flag makes output unusable; downstream GPU consumer needs conservative fallback. Range checks do not certify uniqueness, containment or complete coverage. CPU-built directory is flat across size classes, not a parent/child hierarchy and not yet GPU-built/refitted.
- tests/libraries/spatium_grid.cpp: 2D/3D integer parity and level migration, floating packet coverage and coarse cull parity; standalone CMake target aiverse_spatium_grid_tests / spatium_grid_parity.
- tests/render/spatium_gpu_grid_fixture.h and spatium_gpu_fixture.h: extends existing native Metal/Vulkan/GLES fixtures with grid kernel compilation, compacted-set/counter parity, capacity/alias admission, malformed-block diagnostic and empty-query reset. No native GPU pass yet.
- spatial package bumped to 0.5.0; both skills, feature manifest and policy updated. No engine callers switched.

## Actual verification
Repository checkout unavailable: git ls-remote failed DNS. Reconstructed the two GPU packet headers in isolated test directory. git hash-object verified exact source blobs:
- GpuGridTypes.h dbaf4dc5ebebf3eca79d2265529e9685d7bf9228
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808

Ran a separate local probe grid_packet_probe.cpp against those headers with GCC and Clang using -std=c++20 -Wall -Wextra -Werror -pedantic. Both returned 0 and printed:
GPU packet CPU oracle PASS: 646 entries, 382 blocks, 66 queries, min tested=10
Probe checked input uniqueness, contiguous blocks, conservative enclosure and sorted exact result parity against flat AABB/frustum oracle. The minimum tested-entry count is algorithmic work, not GPU speedup or latency. This probe was not the full checked-in fixture or committed-tree test report.

NOT RUN: full CTest integer grid and previous CPU sparse tests, shader compiler, native RHI, actual GPU dispatch/readback, feature checker, layer check, catalog checks, Mac quick gate and benchmarks. No production migration or merge.

## Next
1. Add wide BVH CPU and GPU traversal with bounded stack/work and conservative quantization. Compare against flat and existing binary BVH; maintain device-resident outputs.
2. GPU-native Morton build/refit and grid construction, GPU-safe overflow/fallback; compare actual native backend performance and memory.
3. Establish canonical engine-owned CPU primitives and migrate all existing call sites by typed semantics; keep deterministic authority on CPU and native hardware acceleration as appropriate backends. Remove duplicates after parity and full gates.
