# TerraWeave Geometry Clipmap — stage 6b handoff

Integration branch: integration/terraweave-macro-20261130

## Pinned integration

- TerraWeave parent: 3c8786c83463b05063d8c95a9959c278883232ea
- MACRO parent: bba314355cd7e0f4b2c716ac166838b8e4fba093
- Common ancestor: aa9a389d2ba9c6621df6f8abe200630080fcb143
- Two-parent integration merge: 126c8bdfd1c8b752626b63ce60d2555932161af6

Compared all 59 TerraWeave changed paths against the pinned source trees.
55 nonoverlapping paths use the exact TerraWeave blobs; the four shared
files (CMakeLists, feature policy, devlog, Renderer3D.h) retain both
branches' insertions. JSON files parsed before publishing. The integration
tree is based on the complete MACRO tree, not the truncated compare list.
Both original branches and main are unchanged.

## Stage source commits

- 12b1972a1836f52b897714e562255afe970e3e81 — TerrainControlMacroProfiles.h:
  canonical material profile/normal-height asset adapter and per-slot U5 packing.
- 6de0f1a43acc01756c31e2b0527aa167f725008e — GeometryClipmapMacroShaders.h:
  canonical appearance kernel in terrain PBR permutations.
- 721b81b339f35006512e786a4e264c5ad4aea57d — TerrainControlPbrBinding.h:
  opt-in retained profile palette and detail cap.
- 0df9c07def53c2a694a346e88b6a3fa5b8d91bef — GeometryClipmapGpuRenderer.h:
  warmed direct/VT/near/far/transition color variants and U5 binding.
- cf4f4e4ea4107a040e6a8c08f231607a0d8eee1c and
  5224b27b561ddf73052a370c31a09a539326ae39 — TerrainControlMacroSampling.h:
  canonical screen-grid candidates, actual selected triangle, near per-sample
  control, detile/mixed normal and relief, procedural/grain appearance.
- 70db0ae9810bda43f257e2f388ebaa1b3722e768 — native mock test source.
- a163d00030511eae68bf7736371b309dd2ade5ae — canonical aiverse_macro linkage.
- 32c1f7112234889e71109ba6fa251386d31083f7,
  8cffa52d9df3ebfd5cc60ea4a8a8f06075523ed8 and
  41644574fa3bbd36b6d2aafc0323411d8a03d1c8 — terrain docs, both skills.

## Architecture / API

TerrainControlMacroPalette borrows the actual canonical MACRO MaterialProfile
and NormalHeightTile per stable terrain asset. Import-time
bakeTerrainMacroRelief uses buildNormalHeightTile. No new solver, material
schema, cloud or authored mesh. The host still supplies the profiles and
decoded texture inputs.

TerrainControlPbrAssets::macroPalette is optional. View cap 0..3, stable
asset/domain IDs and metric repeat validation. U5 is 1552 bytes (32 existing
48-byte appearance records and a fixed-chart-relative render origin).
GeometryClipmapMacroShaderSource retains canonical macroRefineAlbedo;
direct/VT, near/far, regular/seam color use it before existing PBR material
mix and lighting. No additional texture slots or vertex geometry; original
depth and VT feedback are unchanged. GPU pipeline source and binding are
wired, not compiled/visually accepted. Large-chart float precision fade
is conservative, not submicron global-origin support.

TerrainControlMacroSampling uses canonical ScreenGrid, screenLocation,
sampleProjectedTriangle, sampleNormalHeight, evaluateAppearance and
makeScreenPoint. Per-sample near control chooses stable slots and actual
UV/gradient detile taps; host returns actual material texture values.
Mixed colors/normals/height weights reuse terrain semantics. No second
relief offset on a stage-6a displaced base. A single flat granular chart
with neutral rotation/scale and no detile/base displacement can use the
canonical composite relief ray and grain appearance. Other charts retain
continuous candidates. CPU reference only: no frontmost GPU certification,
persistent points or scene depth writes.

## Actual verification

- Pinned tree comparison and two-parent integration completed.
- Source-level JavaScript checks: 8 shader splice variants (regular/seam,
  direct/VT, near/far) retain canonical appearance kernel and no injected
  depth output; 945 independent viewport/tier/budget arithmetic cases.
- Extended geometry_clipmap_gpu_contract native source exercises canonical
  normal bake, grid tiers, mixed/detiled selected-triangle candidate,
  U5 bind, color/depth atlas identity and explicit release.
- git ls-remote in this container failed: Could not resolve host: github.com.
  Native build, CTest, catalog/feature gates, actual shader compilation,
  Metal/Vulkan/GL/GLES rendering and profiling NOT RUN.

Suggested Mac verification (not executed here):

```bash
git fetch origin
git switch integration/terraweave-macro-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-macro
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-macro --target aiverse_geometry_clipmap_gpu_test aiverse_terrain_control_map_test aiverse_macro_screen_tests -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -R '^(geometry_clipmap_gpu_contract|terrain_control_map|macro_screen|macro_material|macro_appearance|macro_analytic)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: Stage 6c

Canonical selected-command replay explicitly blocks custom opaque terrain;
do not bypass it. Add exact selected clipmap replay commands and per-view
owner provenance; preserve all scene occluders, original depth and
projection. Native point/surfel/analytic material variants and actual
screen tile replay/resolve remain pending. Large-world/submicron chart
precision, host asset importer, Studio/MCP, persistence, full-pass parity,
native GPU/visual/performance acceptance remain open. No main merge.
