# SPATIUM — stage 9 temporal visibility cache CPU/GPU
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 32dc0c8b68570428467cf9ba6e9a6098467f374f.
Code and native fixture tip: ddd9ca498ede92d5821de5bf9511b1eeb88d14c1.
Code, tests, skills and manifest tip before this handoff: be20500321cfaac93efff64d5330c8e95a1ebde5.

## Implemented
- engine/spatial/TemporalVisibilityTypes.h: shared exact active-query comparison, world/view/pass and topology/origin/policy/version epochs, revision continuity check, Full/Refresh/Reuse routes, CPU cache with sorted original ordinal results and tested/visible/invalid counters. Identical immutable snapshot reuses result; changed contiguous revision re-evaluates changed object versions only. Cache state is eight bytes per entry, excluding source versions and output.
- engine/spatial/GpuTemporalVisibility.h: versioned GPU state, update and compaction kernels authored in Metal/MSL, Vulkan and portable GLES GLSL, existing reset reused. Full/Refresh issues three ordered dispatches; Reuse issues none. Refresh compares all per-object versions and compacts all results, so it is not sparse indirect scheduling. Invalid input bounds remain visible. CPU and GPU caches are separate; GPU results remain resident. Counter reserved1 reflects number of tests on last encoded dispatch and stays unchanged on Reuse.
- Caller certifies stable ordinals, complete per-object versions for changed XYZ bounds, immutable equal-revision snapshots, and no reuse of per-object versions within versionEpoch. Advance epoch on rollback/replay if revisions or versions can repeat. Query changes (including camera motion), count changes, topology/origin/policy/identity changes, revision gap or rollback to lower revision force full evaluation. This stage does not implement motion-aware incremental frustum traversal, occlusion/HZB history or ECS-authoritative lockstep visibility.
- Caller owns all GPU buffers and exclusive mutation/fence leases. Advance storageEpoch on external cache writes or buffer recycling; changed handles cold-start. Source writes paired with new versions are allowed. Alias/capacity/epoch admission checked; failed/partial encode invalidates cache. Reuse is an encode receipt, not completion. No automatic publication, readback or production consumer switched.
- tests/libraries/spatium_temporal_visibility.cpp: standalone CPU fixture, five sizes including empty, 32 per-object refreshes per size, invalid bounds, reuse, exact camera/query invalidation, key/epoch switches, revision gap and rollback. Registered aiverse_spatium_temporal_tests / spatium_temporal_visibility_parity.
- tests/render/spatium_gpu_temporal_fixture.h and spatium_gpu_fixture.h: adds native route, immutable reuse, versioned upload, cache invalidation, alias refusal, counter and output parity, empty reset. Both spatial skills, feature manifest and API policy updated.

## Actual verification
Full checkout unavailable (git ls-remote failed DNS). Reconstructed exact CPU headers and checked-in fixture in isolated test directory. git hash-object verified:
- TemporalVisibilityTypes.h 1dad28452abbdb0187cdc82f79017865c4121b2f
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808
- spatium_temporal_visibility.cpp 2f2d598c1d4bf3b6ddf65c3a78688e3d43ccf905

Ran exact CPU fixture with g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_temporal_visibility.cpp, then executed binaries. Clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer also executed. All returned 0: SPATIUM temporal CPU parity PASS queries=245. No sanitizer report.

Direct isolated GLES compute probe (Python ctypes EGL, surfaceless OpenGL ES 3.2 Mesa 25.0.7-2, llvmpipe LLVM 19.1.7 software driver): reconstructed GLSL fragments and checked lengths/FNV32 against connector source (GpuTemporalVisibility.h blob 5697ad84672a4fb016ee4200a55fc909163f35cf). Update body 23b9595f, compact body cd7ee318, types df274c56, bindings 1b1bd9f9/7804d0ba, shared predicate 3d9b57c1. Adapted version/precision for direct ES compile. Update, compact and existing reset compiled/linked. Ran 152 device queries (38 steps each at sizes 1,65,1025,8193), checked exact visible sets, state versions and bits, counters including tested entries and invalid bounds. 37,272 aggregate bounds tests in this scenario, 152 observations of unchanged resident result buffers without additional dispatch. All matched. Direct probe is isolated, not checked in; native fixture is durable reproduction. The direct probe exercises GLSL kernels and manually selected refresh/full routes, not C++ RHI dispatch or host reuse routing.

NOT RUN: full CTest, native AIVERSE RHI Metal/Vulkan/GLES, physical GPU timings, NEON runtime, feature/layer/catalog checks, Mac quick gate. Direct Mesa llvmpipe is software GPU execution, not hardware acceptance. No measured latency/VRAM gain or main merge.

## Next
1. Measure CPU/GPU build, update, query, compaction, transfer and synchronization costs; implement adaptive backend router with hysteresis and memory/work budgets. Keep production fallback until native acceptance.
2. Add sparse indirect scheduling, dirty-root compression, rebuild-quality metric and scalable radix sort/GPU grid construction; motion-aware temporal culling/HZB only with certified conservative invalidation.
3. Establish canonical engine-owned generic CPU primitives, consolidate common Morton/sort kernels with LUMA and other existing consumers, migrate all first-party spatial queries by typed parity gates. Preserve deterministic authority on CPU and native hardware acceleration as appropriate backends. Remove redundant implementations only after full acceptance.
