# SPATIUM — stage 3 flat GPU queries
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Stage 2 handoff: 10d079ceedbd150f009661ec19007f3141c41a51.
GPU code and native parity runners tip: 3fc4827f3b0cf3018cf64574fcd0cd50d8292e2a.
Stage code/docs/policy tip before this handoff: ead4e9f35ee277a208d3f1de826ae6bde4f0e1f1.

## Implemented
- engine/spatial/GpuQueryTypes.h: 32-byte float AABB, 144-byte query packet, 16-byte counters; inclusive AABB overlap and inward-plane frustum CPU oracle with conservative numeric margin.
- engine/spatial/GpuQuery.h: actual Metal/MSL and portable Vulkan/GLES3.1 GLSL compute kernels using shared RHI. Separate counter reset and flat parallel query with atomic compaction. GPU-resident uint32 input-index list, capacity at least input count, no runtime readback. Invalid input bounds fail open and increment invalidBounds. Nonfinite checks use shader bit patterns. Host validates query, buffer sizes and aliases, capability and frame admission. Empty input resets counters. No claim of execution completion from encoding success.
- Caller owns input/output buffer leases and stable-ID mapping; float presentation is not authoritative lockstep ECS. Output ordering is unspecified. No automatic migration or renderer route switch. On rejected dispatch caller must preserve CPU fallback; GPU buffer lifetime follows last consumer fence.
- tests/libraries/spatium_gpu_contract.cpp: CPU oracle/layout and boundary validation.
- tests/render/spatium_gpu_fixture.h and spatium_gpu_metal.mm, spatium_gpu_vulkan.cpp, spatium_gpu_gles.cpp: native acceptance across 129 inputs, AABB/frustum, malformed bounds, alias/size refusal, empty query, counter resets and sorted-set parity. Root CMake registers native runners (Metal opt-in AIVERSE_SPATIUM_METAL_GPU_TESTS=ON); standalone library CMake registers CPU contract. Skip code 77 is unavailable, not PASS.
- Existing spatial skills, roadmap, feature policy and manifest updated.

## Actual verification
No repository checkout in build container (git ls-remote DNS failed). Reconstructed only the two self-contained source files from the connector. Verified exact git blob hashes: GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808 and spatium_gpu_contract.cpp 765b9c3b4b96c44f0a441374e5b6bce5ae413900. Both matched byte-for-byte.
Ran from isolated source directory:
  c++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_gpu_contract.cpp -o gpu_contract && ./gpu_contract
  clang++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_gpu_contract.cpp -o gpu_contract_clang && ./gpu_contract_clang
Both returned 0 and printed SPATIUM GPU packet and CPU presentation oracle PASS.
This is isolated CPU validation only; not a full committed-tree test report. GPU shader compilation, native RHI dispatch, CMake integration, actual GPU readback, sparse CPU fixture, performance, catalog generation, feature checker, layer check and Mac quick gate NOT RUN. No measured acceleration claims.

## Next
1. Run root CMake focused CPU and native GPU tests; for Metal set AIVERSE_SPATIUM_METAL_GPU_TESTS=ON and build aiverse_spatium_gpu_contract and aiverse_spatium_gpu_metal, then ctest -R '^spatium_gpu_(contract|metal)$' --output-on-failure. Vulkan/GLES native targets on supported Linux. Verify CPU sparse tests separately in standalone library project. Record real results.
2. Add portable GPU wide BVH traversal and hierarchical hash/grid backend, GPU-resident refit/update and stable typed output contract. Keep capacity overflow/invalid topology explicit and conservative. Benchmark flat versus hierarchical paths without synchronous readback.
3. Establish canonical engine-owned generic CPU spatial primitives before engine-wide consumer migration; no engine-to-library includes or duplicate implementation. Migrate by typed semantics with old/new parity, preserve hardware RT and specialized acceleration as appropriate backends, remove redundant first-party queries after review.
