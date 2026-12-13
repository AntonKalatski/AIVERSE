# MACRO Stage 05 — shared scene budgets and CPU surface candidates

Branch: `feature/macro-microgeometry-20261130`.
Stage 04 base: `f1ad556617f9c5be32ce25f7da59d7cbe7c49a0b`.
Scene planner: `61d6a560614322b40d8499a508889358b5ed6735`.
Surface generation: `24c2f4249e1660b4d47d49f8105e76277c08aae7`.
CMake: `b96d95a981fcc6c0384e9fb73e2830dac8e19710`.
Test source: `5e4b24a121ad28631aec2589561346aa80a5fe81`.
Manifest/doc state: `8ddf0afbcc0834e9cb96c0c9dde79b7bbf70dc97`.

## Implementation and public API
- Macro.h/.cpp: ScenePatch, PatchSelection, ScenePlan and planScene. One
  camera/pass has a common node/region/explicit-cell budget. Nearest root
  bounds first, deterministic canonical tie breaking. Unavailable, disabled
  and budget-limited roots keep implicit ordinary base coverage.
- MacroSurface.h/.cpp: configureReliefPatch, reliefCellMetres, SurfaceUv,
  validateSurfaceUv, buildReliefMesh, buildGranularRegion, surfaceToWorld.
  Normal/normalHeight generate a regular relief grid from reconstructed or
  authored height; Macro3 emits actual indexed vertices/triangles with
  geometry normal, texture-space normal and periodic UV. Granular emits
  bounded stable grain records with height and normal sampled at grain centre.
- MacroMaterial.h reuses the pure surface helpers; no new material or physics
  owner. Existing Model/Material and renderer submission remain authoritative.
- CMakeLists.txt compiles MacroSurface.cpp into aiverse_macro and adds
  macro_scene CTest. tests/render/macro_scene.cpp covers common budgets,
  ordering, fallback, transactionality, same-resolution seams, winding,
  metric UV mapping, grain determinism and candidate budgets.
- docs/macro.md, skill, feature manifest and feature policy updated.

## Verification
Tests NOT RUN. The connector can read/write the repository but the execution
environment cannot resolve github.com (Stage 04 check), so there is no full
checkout or Metal/Vulkan build. No claimed visual result.

On a compatible configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_tests aiverse_macro_material_tests aiverse_macro_scene_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(reference|material|scene)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Limitations and next
PlanScene is nearest-root-first, not globally optimal child selection.
SurfaceBudget is per expansion; the host must decrement a global vertex/index
and grain expansion budget over the selected patches. Surface mappings are
caller-provided planar canonical charts with orthogonal metric UV axes.
No mixed-resolution stitching, material residual normals, UV chart extraction,
automatic bake-cache lifetime, real RHI submission or GPU compute. Coarser
normal relief tiers keep the base; granular candidate records are not drawn.
Never suppress base depth or coverage using this reference alone.
Next: renderer-owned chart extraction/bake cache, global expansion and upload
budget, actual portable CPU/RHI visible geometry with coverage-safe base
fallback, then Metal/Vulkan compute/indirect and multi-view/STRATA parity.
No main merge.
