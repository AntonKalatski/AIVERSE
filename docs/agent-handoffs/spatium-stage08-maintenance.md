# SPATIUM — stage 8 selective GPU refit and native compression
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 3b72c2265c0f3af79c390206407985b128455be3.
Implementation/native fixture tip: bd474da640f81cc65f71a766b477520496f5dd2a.
Code, tests, skills and manifest tip before this handoff: 4e810bd1ee473c7d35ae6bbdaa79ec37024d3ca5.

## Implemented
- engine/spatial/GpuMortonMaintenanceTypes.h: work and allocation plan, deterministic inverse permutation and leaf-to-node mapping, CPU selective refit reference. Duplicate dirty IDs collapse into a single leaf update; invalid dirty ordinal or inconsistent inverse forces all leaves to refresh.
- engine/spatial/GpuMortonMaintenance.h: six compute kernels authored for Metal/MSL, Vulkan and portable GLES GLSL. Generate inverse permutation once per trusted Morton topology. Selective refit uses four ordered dispatches: clear dirty flags, mark dirty leaves from source ordinals, refresh exact entries and leaf AABBs, recompute affected parent and root bounds. An individual dirty ordinal touches at most one leaf, one intermediate parent and one root. The implementation still scans flags over all leaves/roots; not sparse indirect scheduling. Full refresh remains a safe fallback and admission budgets include it. Stage 7 leaf scratch is not maintained; full refit regenerates it.
- GPU compression: one dispatch per whole forest, 32-byte root-local quantized records from the existing 48-byte plain nodes. Exact entry buffer shared. Conservative guard bins and containment check, fail-open bounds. Existing GpuQuantizedBvhQuery consumes output without intermediate readback. Compression must be repeated after refit; plain and compact buffers coexist during maintenance, so format savings do not equal peak VRAM savings. Dirty-root-only compression is not implemented.
- GpuQuantizedBvhTypes.h: extracted quantizeTrustedWidePacket for CPU reference; preserves existing builder API. Trusted packet contract remains.
- Caller owns source, inverse, dirty list, flags, entries, nodes and compact output. Complete dirty ordinal list, stable topology revision, nonaliasing buffers, exclusive mutation lease and GPU fences mandatory. Borrowed binding is invalid if underlying permutation/topology/storage changes. Partial encode failures invalidate output. No automatic publication or production consumer switched.
- tests/libraries/spatium_morton_maintenance.cpp: exact CPU reference coverage, 12 scene sizes including tail roots, duplicate/invalid ordinal, extreme and invalid bounds, sparse mutation count, compact query parity; registered aiverse_spatium_maintenance_tests / spatium_morton_maintenance_parity.
- tests/render/spatium_gpu_maintenance_fixture.h and spatium_gpu_fixture.h: adds native build/prepare/refit/compress and same-frame plain/compact queries, inverse and flag diagnostics, alias/budget/revision rejection. Both spatial skills, feature manifest and API policy updated.

## Actual verification
Full checkout unavailable (git ls-remote DNS failed). Reconstructed exact CPU headers and checked-in fixture in isolated test directory. git hash-object verified:
- GpuMortonMaintenanceTypes.h 096b4ebbb6ebb42fb0472c31f558c2aca49e9253
- GpuMortonBvhTypes.h 7f0e0f40ffc5a443571ece4ac8e750cfcbd1ef83
- GpuQuantizedBvhTypes.h 48284487dece420e4e3712e9410a7aa337ca1bb8
- GpuWideBvhTypes.h 59052fe135ed603c8892246d6e7413bcdd27f198
- GpuGridTypes.h dbaf4dc5ebebf3eca79d2265529e9685d7bf9228
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808
- SpatialSimd.h 0e91dc527adf412b18fb75281bc11fd11da7726c
- spatium_morton_maintenance.cpp 1e586cb8a9566b5a988ae72acdfe9c0420ccf16e

Ran exact CPU fixture with g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_morton_maintenance.cpp, then executed binaries. Clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer also executed. All returned 0: SPATIUM Morton maintenance CPU parity PASS cases=12 queries=408. No sanitizer report.

Direct isolated GLES compute probe (Python ctypes EGL, surfaceless OpenGL ES 3.2 Mesa 25.0.7-2, llvmpipe LLVM 19.1.7 software driver): reconstructed exact GLSL fragments and checked their lengths and FNV32 against connector source (maintenance header blob c9beedc48b99aee893c00a1814abb0ab12ff7320). Maintenance math bc6017dd; bodies 4eadfc8a/37de5d61/9c5fa6ed/2b18e83e/da63367b/e5fa6630; bindings b00aacc1/684eeb49/055d1cc9/0a4d093c/3fe1eca6/d38207bb; compact decode 48a9e613. Adapted version/precision for direct ES compile. Five existing build shaders, wide/reset, six maintenance shaders and compact traversal compiled/linked. Ran 47 build/update scenarios across 12 sizes (1 to 4097), 188 direct device AABB/frustum queries and 799 CPU AABB queries on readback. Verified inverse permutation, dirty flags, bounded changed node counts, conservative invalid-ordinal refresh, exact entry/node/query parity. All matched. Direct probe is isolated, not checked in; native fixture is durable reproduction.

NOT RUN: full CTest, native AIVERSE RHI Metal/Vulkan/GLES, physical GPU timings, NEON runtime, feature/layer/catalog checks, Mac quick gate. Direct Mesa llvmpipe is software GPU execution, not hardware acceptance. No measured latency/VRAM gain or main merge.

## Next
1. Add temporal visibility/query cache and invalidation, with per-camera/world revision and conservative moving-object handling.
2. Add sparse indirect scheduling, dirty-root compression and adaptive rebuild quality metric, scalable radix sort/GPU grid construction and measured CPU/GPU route selection.
3. Establish canonical engine-owned generic CPU primitives, consolidate common Morton/sort kernels with LUMA and other existing consumers, migrate all first-party spatial queries by typed parity gates. Preserve deterministic authority on CPU and native hardware acceleration as appropriate backends. Remove redundant implementations only after full acceptance.
