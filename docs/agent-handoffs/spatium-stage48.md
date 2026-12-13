# Handoff — SPATIUM stage 48: cube-sphere in SPATIUM, points on a sphere

Asked 2026-12-12: path search on planets and in 3D for NAV and SPATIUM. This thread owns the SPATIUM part
(engine/spatial); NAV planet search is a separate NAV thread and builds on this stage.

## Inventory first (move, don't duplicate)
- The engine's only Fixed cube-sphere was `engine/game/Sphere.h/.cpp` (namespace game). MOVED to
  `engine/spatial/CubeSphere.h/.cpp`, namespace `aiverse::spatial`, code unchanged; all callers in engine/world,
  engine/game, engine/view, apps/editor, apps/studio-native, libraries/include/aiverselib/world and tests switched.
  `CubeSphere.cpp` now builds into `aiverse_engine` (was `aiverse_game`).
- `Surface::bucketsAround` body moved verbatim into `spatial::cubeSphereCellsAround`; Surface calls it.
- Left as they are: the render-only double cube-sphere in LumaWeave (other convention) and float view maths in
  GamePlanet (presentation only).

## Added
- `SphereIndex.h`: unit directions (Q16 raw) bucketed by CubeSphere cells; `cap(q, chord)` with exact squared
  chords, `nearest(q, k)` by (chord^2, id); `sphereChordForTurns` (conservative, rounded up).
- `GpuSphereIndex.h`: cap rows (smallest ids kept) and k-nearest (k <= 32), bit-identical.
- `GpuCubeSphere.h`: GPU twin of `CubeSphere::cellFromDir` (warp table from `edgeWarp`).

## Evidence (Linux x64, this container)
- `spatium_structures48`: PASS (brute force; face sizes 1/4/8/16; seams, cube corners, duplicates).
- `AIVERSE_SPATIUM_GPU_ONLY=48` on lavapipe (Vulkan) and llvmpipe (GLES): cube-sphere cellFromDir (34512 dirs)
  and sphere cap/kNN (4587524 cap hits) PASS, bit-identical.
- `aiverse_tests`: 279625 checks, 0 failed. CTest planet/snow/caves set (nereid sphere water, caverns planet
  authority, physis planet snowpack, snow contacts, planet snow tracks/mesh/region/optical/GI/leaf): 11/11 PASS.

## Not run
- Metal, Mac quick gate, Android; Studio native app not rebuilt here. Merged first per the user's rule.

## Next
- Stage 49: common spherical cell topology (cube-sphere default + geodesic icosphere) with GPU twin.
- NAV thread: planet search on `spatial::CubeSphere` (neighbors8, offset, cubeSphereCellsAround).
