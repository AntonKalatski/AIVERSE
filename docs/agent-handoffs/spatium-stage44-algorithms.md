# SPATIUM stage 44 — fourteen new spatial algorithms

Branch `spatium-stage44`: stage commit `6df998aed3` (44a, algorithms + migrations), merge of main `2f5045fc1f`
(`02c63a4de2`), this handoff 44b.

## Added (engine/spatial, header-only)
QuadtreeLod, OrientedBox, ClusteredLightGrid + GpuClusteredLights, JumpFlood + GpuJumpFlood, GpuPlocTypes +
GpuPlocBuild (GPU PLOC build and refit), CompressedWideBvh, SparseBrickVolume, Tetrahedralization, KdTree,
BoundingSphere, PotentiallyVisibleSet, RayPacket, MotionBvh, IncrementalSap. API summary in
`skills/core/aiverse-spatial/SKILL.md` (stage 44 section).

## Owners migrated (results unchanged, legacy parity in `spatium_lod_obb44`)
- `engine/render/Macro.cpp` planView and `engine/view/game/GamePlanetRender.cpp` chunk walk use
  `refineQuadtreeDepthFirst` (planet parity runs a verbatim legacy loop with device checks mocked; the .cpp is
  compiled in the full build).
- `engine/physics/StaticBoxOrientation.h`, `StaticBoxBatch.h` use `OrientedBox` SAT/extent (same tolerances).
- `engine/render/LocalFog.cpp` box distance uses `obbSignedDistance` (100000 samples bit-identical).
- Not migrated on purpose: Fixed-point combat hitboxes (`engine/mechanics/CombatActions.h`, authoritative Fixed,
  OrientedBox is float/double), IK sphere-OBB contact generation (`AnimationContacts.cpp`, narrow phase),
  `PlanetSnowRegionMesh.h` (no partition algorithm).

## Evidence (Linux container; real runs)
- Full build `ninja -j2`: OK.
- CTest (non-GPU labels): 784/785 passed; only `aiverse_net_tests` failed (no IPv6, known). New tests
  `spatium_structures44`, `spatium_queries44`, `spatium_lights_jfa44`, `spatium_gpu_builds44_cpu`,
  `spatium_lod_obb44` pass; `local_fog`, MACRO and physics suites pass.
- CPU tests also built with g++ and clang++ `-Wpedantic -Werror` and run under g++ ASan/UBSan by the authors.
- `aiverse_spatium_gpu_vulkan` (lavapipe): PASS — clustered lights 72449/72449 clusters bit-exact, JFA all
  variants bit-exact, GPU PLOC build/refit bit-identical to the CPU reference (n=3001, 700, 70001) with forest
  rays/AABB consumers bit-exact, CWBVH rays 3000/3000 bit-exact; previous fixtures still pass.
- `aiverse_spatium_gpu_gles` (llvmpipe, `LIBGL_ALWAYS_SOFTWARE=1`): PASS, same fixtures.
- Site check 0 errors, skills catalog OK, feature gate 0 errors.

## Limits / not run
- Metal shaders not compiled; Mac quick gate and Android Vulkan not run (no device reachable from the
  container).
- GPU PLOC tree quality 1.17x the CPU PLOC SAH proxy (10-bit Morton key); leftover clusters merged by a
  one-thread finish pass. CWBVH cooked on CPU only.
- Clustered lights / tetrahedralization / JFA are library building blocks, not yet wired into the lighting
  pipeline.

## Next
Metal/Android validation; wire clustered lights and probe tetrahedralization into lighting; GPU PLOC key width.
