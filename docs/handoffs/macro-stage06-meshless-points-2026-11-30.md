# MACRO Stage 06 — meshless deep-zoom virtual points

Branch: `feature/macro-microgeometry-20261130`.
Stage 05 base: `0db3d93bdf318d80a6a21acf99a68dc6b2ebbdf7`.
Withdrawn temporary indexed model experiment: `bccbcc25888785cc6d40ac9e296d58da260641da`.
Removal of standalone model route: `36537a11ebbbaae91f2121f4e3cb8fb4debc5c8f`.
Analytic relief/cell tests: `49b7165b8f731fa4139a68f6c03f79dcd934cf77`.
Virtual point implementation: `4fa9fcb401731dabd2ed5d11f1478c3ff45d5617`.
Point test source: `b8615561df295ef27cfa13ae294bc1ba6b2be1d2`.
CMake: `934e14ffc8d78af43254c8e22821eb214f442414`.
Manifest update: `e78bdc8e54d1136015df4b29e75f7c96408b45f5`.

Owner clarified MACRO has no separate mesh and must permit many points and
very large magnification. This supersedes the indexed CPU reference and
standalone ModelDraw experiment. Renderer3D and CMake/policy temporary
replacement changes were restored with forward commits; no force push.
No independent Model or index/vertex microgeometry mesh is part of MACRO.

Implementation:
- Macro.h/.cpp: Macro3 representation is Analytic, analyticPixels threshold.
- MacroSurface.h/.cpp: ReliefCell and buildReliefCells replace indexed
  ReliefMesh/buildReliefMesh. Four signed corner heights, centre tangent
  normal, canonical UV. No vertices or indices. All explicit tiers may
  request bounded analytic-cell descriptors.
- MacroVirtualPoints.h/.cpp: six implicit cube-sphere face quadtrees, rotated
  ellipsoid surface with double-precision grain-centred sample offsets and
  normals, integer PointCell IDs, O(1) address-space count and point sampling.
  planVirtualPoints uses a bounded priority frontier ordered by projected
  footprint and conservative local frustum sphere tests. Minimum physical
  spacing and maxDepth cap refinement. Up to 24 subdivision levels;
  logical count is not actual GPU throughput. No stored full cloud.
- tests/render/macro.cpp, macro_scene.cpp and macro_virtual_points.cpp:
  updated tier names, shared relief-cell boundaries and depth/budget tests.
- CMake, feature policy, manifest, documentation, skill updated. Separate
  screen-driven point reference work is in the same branch; its integration
  status must be checked independently and is not certified by this handoff.

Verification: NOT RUN. No full checkout, no real Metal/Vulkan frame.
On a compatible configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_tests aiverse_macro_material_tests aiverse_macro_scene_tests aiverse_macro_virtual_points_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(reference|material|scene|virtual_points)$' --output-on-failure
```
Run the skill catalog/feature checks after finishing remaining feature work.
Limitations: reference shape is an ellipsoid; no real microcracks/crystal
shape generation, occlusion between faces, seamless hierarchical transition,
coverage proof or shader analytic intersection yet. Caller owns shared
per-view budget across grains. Keep the existing LOD/STRATA substrate.
Next: screen-driven GPU evaluation of frontmost eligible base surface;
compute/binning and analytic intersection/splat raster with bounded samples,
real depth/normal/PBR handling, local precision, real Metal and Vulkan
acceptance. No separate Model. No merge to main.
