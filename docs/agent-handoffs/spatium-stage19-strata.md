# SPATIUM — stage 19 STRATA homogeneous clip predicate migration

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 5b532897e043ba93114d6b0808419fd6711d3b90.
CPU and shader consumer implementation: e736bfc037d6c0a072a3e3bb24a8e5259854172a.
Code, tests, catalog, skills and manifest tip before this handoff: 5f2c08c26989fe128afa45edc1a6a1ad0d706e80.

## Delivered
- engine/spatial/HomogeneousClip.h: backend-neutral eight-corner exact homogeneous clip rejection, explicit MinusOneToOne / ZeroToOne depth policy, strict comparisons and fail-open on any nonfinite transformed corner. Caller retains existing matrix transformation arithmetic. No perspective divide, no change to View's four-plane or SPATIUM conservative plane predicate.
- engine/spatial/HomogeneousClipShader.h: one reusable source body for Metal and GLSL, with temporary backend type/nonfinite macros. Explicit depth convention parameter; no descriptor or buffer layout changes.
- engine/render/Geometry.cpp and StrataView.cpp: CPU final visibility uses existing [-w,w] semantics; CPU coarsenOutsideFrustum preserves config.clipDepthZeroToOne. Projected error and hierarchy selection unchanged.
- engine/render/StrataGpuCulling.cpp and StrataVulkanCullingShaders.h: existing Metal/Vulkan selection uses shared exact clip fragment, zeroToOne=false as before. Shader source concatenated once with static storage lifetime; retained existing Vulkan source pointer for fixtures and #version-first complete-caster definition. No changes to temporal refinement, residency, metadata ABI, counters, GPU traversal, barriers or exclusive Renderer3D draw ownership. This is predicate migration, not substitution of STRATA's hierarchy with SPATIUM Morton/compact BVH or activation of measured GPU routes.
- tests/libraries/spatium_clip.cpp: exact legacy counter oracle, both depth conventions, dyadic transform/box cases, invalid coordinates and late invalid corner. Optional --glsl and --cases modes export same shared GLSL fragment and binary std430 parity rows. Registered aiverse_spatium_clip_tests / spatium_clip_parity.
- Spatial package version 0.15.0, shared and STRATA skills, API policy, feature manifest and migration ledger updated.

## Actual verification
Reconstructed these three exact checked-in files and verified git hash-object equality:
- engine/spatial/HomogeneousClip.h 3eda2b601a34cabcf136ca5146808a333bcfd4b6
- engine/spatial/HomogeneousClipShader.h e2f7d1e30151d5eee2b272b1e8bf86131ac8ceae
- tests/libraries/spatium_clip.cpp 80cfc6309fad5e53442c06c8fd0643127faa5007

Compiled and ran the exact fixture with g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. and with clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I. All three returned zero:
`SPATIUM homogeneous clip CPU parity PASS cases=17854 rejected=14628 retained=3226`.
No sanitizer report. The fixture uses an independent column-major float transform and old six-counter reduction, not a linked Geometry/StrataView consumer.

Direct isolated GLES compute probe (Python ctypes EGL, surfaceless, OpenGL ES 3.2 Mesa 25.0.7-2, llvmpipe LLVM 19.1.7, 256 bits): generated source using the exact fixture --glsl and input records using --cases. Compiled and linked shader; uploaded 17,854 std430 records, dispatched ceil(count/64), synchronized and read back output. All 17,854 results matched CPU reference, zero mismatches. Includes both depth policies, dyadic transforms and nonfinite cases. Probe harness is isolated and not checked in; fixture exports reproducible source and inputs. This is shared GLSL fragment execution on software renderer, not complete STRATA shader, Vulkan SPIR-V, MSL, or RHI validation.

## Blockers / limitations
Retried git ls-remote; github.com DNS resolution failed. Full checkout, full CTest, linked native Geometry/STRATA consumer compilation, actual Metal/Vulkan shader compile/execution, physical GPU and image/depth/multiview parity, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. Main advanced independently: at implementation/test inspection branch was 243 ahead and 28 behind. Reconcile concurrent changes before integration. No force push or main merge. No performance claim. The conservative clipmap helper, ordinary GPU scene draw predicates and STRATA actual adaptive spatial backend integration are still pending.

## Next
1. Inspect ordinary GpuSceneCulling/GpuSceneDrawCommands and ConservativeClipAabb contracts; consolidate compatible predicates without changing their distinct invalid-input/depth/margin behavior. Then integrate SPATIUM broad-phase candidates at STRATA's existing resource/visibility owner boundary, only with completed-device parity, certified bounds, leases and conservative fallback. Do not replace cluster LOD/residency traversal with an unrelated flat result or introduce duplicate draw authority.
2. Continue LumaWeave, VFX, AI/network/picking and remaining specialized terrain/water queries. Physical GPU telemetry and live measured route publication remain outstanding.
3. Reconcile main and execute native gates before merge.
