# SPATIUM — stage 7 GPU Morton build and topology-stable refit
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 11f5de152e795c8c36b00c21f6f03852b59752f6.
Build and native fixture implementation: 6a290b1fe0edf6fc2e7fd43b8987baa866288e2d.
Code, tests, skills and manifest tip before this handoff: 6d461cbca868c66e59d1b9d154af75c356143264.

## Implemented
- engine/spatial/GpuMortonBvhTypes.h: bounded CPU plan, 30-bit Morton key with unique ordinal tie-break, non-power-of-two merge-rank reference, exact leaf bounds and balanced BVH8 forest topology oracle. Max 4,000,000 entries; <=8 entries per leaf and <=64 leaves/73 nodes per root.
- engine/spatial/GpuMortonBvhBuild.h: five compute kernels for Metal/MSL, Vulkan and portable GLES GLSL. Generate keys, merge-rank sort ping-pong buffers, scatter original AABBs and indices, build leaf bounds, assemble forest in GPU memory. Full build requires no CPU geometry readback or CPU topology upload. Refit retains the GPU permutation and repeats scatter/leaves/roots. It updates all nodes, not dirty-only. Existing GpuWideBvhQuery consumes the uncompressed result without intermediate readback. Invalid input bounds propagate conservative bypass flags. Domain only affects Morton order, not exact leaf queries.
- Caller owns six storage buffers, validates work budget, certifies stable topology revision, and pins resources through the last consumer fence. Failed/partially encoded output must not publish. The permutation receipt is a trusted caller-owned lease, not an independent GPU lifetime manager; overwriting/releasing its key buffer invalidates refit. Empty GPU build is rejected; use existing empty query reset.
- Balanced Morton forest is not Karras/radix-tree LBVH, SAH, linear-time radix sort, GPU compression or adaptive rebuild policy. Existing LUMA triangle Morton implementation remains unchanged; common kernel extraction and consumer migration must be coordinated with its owner.
- tests/libraries/spatium_morton_bvh.cpp: key interleave, merge ties/tails, tree coverage and topology, exact AABB/frustum query parity and permutation refit. Registered aiverse_spatium_morton_tests / spatium_morton_bvh_parity.
- tests/render/spatium_gpu_morton_fixture.h and spatium_gpu_fixture.h: adds native build/query/refit, sorted permutation, node parity, alias/work/topology refusal to Metal/Vulkan/GLES hosts. Native RHI fixtures authored but not executed.
- Both spatial skills, feature manifest and API policy updated. No engine callers switched.

## Actual verification
Full checkout unavailable (git ls-remote failed DNS). Reconstructed exact CPU headers and checked-in fixture in isolated test directory. git hash-object verified:
- GpuMortonBvhTypes.h 7f0e0f40ffc5a443571ece4ac8e750cfcbd1ef83
- GpuMortonBvhBuild.h 4cd042941069b22934fbb1499cbbf04a5a2c0eac
- spatium_morton_bvh.cpp 4752d8e020eb0fe085ea5e8640afc56f8eb93e54
- GpuWideBvhTypes.h 59052fe135ed603c8892246d6e7413bcdd27f198
- GpuGridTypes.h dbaf4dc5ebebf3eca79d2265529e9685d7bf9228
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808

Exact CPU fixture: g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_morton_bvh.cpp, then executed binaries. Clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer also executed. All returned 0; 43 cases, 1462 queries; no sanitizer report.

Direct isolated GLES compute probe (Python ctypes EGL, surfaceless OpenGL ES 3.2 Mesa 25.0.7-2, llvmpipe LLVM 19.1.7 software driver): extracted exact shader bodies/types/bindings from hash-matched GpuMortonBvhBuild.h; shared predicate and existing wide traversal fragments checked by FNV32 (3d9b57c1, 5d9f9f9e, 0b2d730a, 9d431d34). Adapted GLSL version/precision for direct ES compile. Five build shaders plus wide traversal and reset compiled/linked. Executed 12 input sizes (1 to 4097), full build and refit each; validated permutations, entry/node bounds and topology, 48 direct device AABB/frustum queries without intermediate CPU tree readback, 408 CPU AABB queries on readback. All matched. Probe is isolated and not checked in; native fixture is the durable in-repo reproduction. This verifies software compute execution, not hardware GPU or AIVERSE RHI integration.

One-million-entry plan: 144532 node records including root directory; 20 merge rounds, 24 build dispatches vs 3 refit dispatches. Logical work estimate 293519532 vs 2519532. No measured latency, GPU speedup or quality claim.

NOT RUN: full CTest, native RHI Metal/Vulkan/GLES, native Metal shader compilation, physical GPU timings, feature/layer/catalog checks, Mac quick gate. No main merge.

## Next
1. Add GPU dirty-leaf/ancestor refit and adaptive quality-driven rebuild, GPU quantized encoding, scalable radix sorting and GPU grid construction. Benchmark on physical GPU; compare against existing CPU and GPU paths.
2. Add temporal query caches and measured CPU/GPU route selection, including resource/transfer/fence costs. Extend query types where needed.
3. Establish canonical engine-owned generic CPU primitives, consolidate common Morton/sort kernels with LUMA and other existing consumers, migrate all first-party spatial queries by typed parity gates. Preserve deterministic authority on CPU and native hardware acceleration as appropriate backends. Remove redundant implementations only after full acceptance.
