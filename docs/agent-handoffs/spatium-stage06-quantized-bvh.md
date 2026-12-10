# SPATIUM — stage 6 compressed wide BVH and SIMD presentation
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 671a362816b04b11233a0da34f6087fb3bb7a372.
Implementation and fixtures: e6bcaca5c6f0506c188c12ef70c87ce97f189f18.
Code, tests, skills and manifest tip before this handoff: 611dc620d58c226233b64e7581238fcd0617124c.

## Implemented
- engine/spatial/GpuQuantizedBvhTypes.h: 32-byte root/node record (48 previously), six 16-bit quantized endpoints, root-local exact float frames, outward guard bins and conservative FP32 decode padding. Original leaf entry bounds retained. Invalid/uncertifiable coarse bounds bypass rejection. The same compact packet can be queried on CPU with sorted original input indices and visited/tested/invalid stats.
- engine/spatial/SpatialSimd.h: validated float AABB overlap using SSE2, ARM NEON or scalar fallback; padding lane ignored. Frustum predicate remains scalar. Not integer ECS SIMD or multi-node SoA.
- engine/spatial/GpuWideBvhQuery.h: common stackless GPU shader traversal with plain or compact storage specialization. GpuWideBvhQuery and GpuQuantizedBvhQuery share admission, counter reset, buffer checks, lifecycle and GPU-resident compaction. Metal/MSL, Vulkan and GLES3.1 GLSL source authored. Trusted immutable packet required; bad visited metadata flags invalidPacket and downstream must use safe fallback. No runtime readback required; owner retains leases until last consumer fence.
- tests/libraries/spatium_quantized_bvh.cpp: exact leaf parity, outward enclosure, malformed directory rejection, SIMD versus scalar predicate, empty and degenerate/extreme input. Standalone CMake target aiverse_spatium_quantized_tests / spatium_quantized_bvh_parity.
- tests/render/spatium_gpu_wide_fixture.h: adds compact variants to existing native Metal/Vulkan/GLES fixture. Both widths, invalid root, AABB/frustum, empty reset and GPU set parity.
- Both spatial skills, feature manifest and API policy updated. No engine callers switched; integer Bvh ABI unchanged this stage. No library package version change (new API is engine-owned presentation).

## Actual verification
Full checkout unavailable (git ls-remote failed DNS). Reconstructed exact six source files in isolated directory, git hash-object verified these blob hashes:
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808
- GpuGridTypes.h dbaf4dc5ebebf3eca79d2265529e9685d7bf9228
- GpuWideBvhTypes.h 59052fe135ed603c8892246d6e7413bcdd27f198
- SpatialSimd.h 0e91dc527adf412b18fb75281bc11fd11da7726c
- GpuQuantizedBvhTypes.h bd320c61cc17253dabb4262b6cb5ebd35ed435e0
- spatium_quantized_bvh.cpp 673da81ff167fbb4043010c09ab41a55d47faad2

Executed exact checked-in CPU fixture with:
- g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_quantized_bvh.cpp -o <binary>, then executed binary: both PASS, SIMD=1 (SSE2).
- GCC same flags plus -U__SSE2__: PASS, SIMD=0 (forced scalar implementation).
- clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I. tests/libraries/spatium_quantized_bvh.cpp -o <binary>, then executed binary: PASS, no sanitizer report.

2182-object scene, 130 AABB/frustum queries per width; additional 13-object extreme/degenerate scene and empty case also passed (780 queries total across cases and widths). BVH4 node buffer 132576 -> 88384 bytes; BVH8 114048 -> 76032 bytes. Exactly one third fewer logical node bytes. Entry buffer unchanged; no timing, bandwidth or whole-index performance claims. Minimum tested entries 9 in main scene.
No committed-tree test evidence: full CTest, shader compilation, native RHI/device execution, NEON runtime, feature/layer/catalog checks, Mac quick gate and benchmarks NOT RUN.

## Next
1. GPU-native Morton/LBVH build and refit with ordered passes and bounded work; support conservative compression after GPU refit or use uncompressed fallback. GPU grid construction/refit and resident buffers.
2. CPU integer SIMD/multi-node SoA and measured automatic CPU/GPU route selection; do not infer speed from node count or bytes alone.
3. Establish canonical engine-owned generic CPU primitives and migrate all first-party spatial queries by semantics and parity gates; keep deterministic authority on CPU and native hardware acceleration as appropriate backends. Remove redundant implementations only after full acceptance.
