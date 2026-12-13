# TerraWeave Geometry Clipmap — stage 6c2a handoff

Integration branch: integration/terraweave-macro-20261130.
Previous HEAD: 4dc17a9966cb1e109651e35f1de2d433c1995b6e (6c1).
Both original branches and main remain untouched.

## Source commits

- 43471fd246e9c70039ab73396f648222fa57a5eb — TerrainControlMacroGrains.h: canonical analytic parameter packing, 32-slot U6.
- 97a6e567aa379f97be1b506735e5ab568710be08 — GeometryClipmapMacroGrainShaders.h: main/native-centre/base/candidate GLSL/MSL source variants.
- 0c7671ed4004b1467cc4b06124b263063bd0dd70 — geometry_clipmap_gpu_test.cpp: pack/refusal and all 32 source permutation regression cases.

## API and implementation

packTerrainControlMacroGrains accepts an already validated terrain material
palette, view detail cap, displaced-base status, and actual camera direction/
projection/depth convention. It reuses macro::packAnalyticGpu. 3584-byte
aligned U6 (Metal buffer 7) contains 32 canonical 112-byte records. The
existing U5 chart offset is required; grain chart coordinates are physical
world X/Z relative to the fixed palette anchor, never wrapped UV or pixel IDs.
No duplicated grain solver, separate mesh, vertex buffer or point cloud.
A zero slot remains ordinary; cap below Macro3, base displacement,
invalid camera/profile, baked NormalHeightTile and non-granular profiles
are refused by the packer. This deliberately isolates the canonical
grain-only path before the composite height/grain extension.

geometryClipmapMacroGrainShaderSource reuses the ordinary PBR/appearance
or exact cropped replay source and canonical kAnalyticGlsl/kAnalyticMsl.
Per-fragment eligibility uses the actual decoded near control, valid
material slots, unambiguous single effective material, neutral rotation
and scale, no detile, nearly flat geometric normal and a conservative
margin around the categorical cell boundary. The margin covers the
3x3 grain neighbourhood, footprint and float precision; distant chart
operands are conservatively rejected.

Main, native-centre and candidate trace the same canonical grain ray,
using original frame projection and base depth. Base never traces or
writes new depth. Valid complete hits resample existing terrain PBR and
appearance at the hit position, stretch derivatives to the hit footprint,
and rotate the sampled normal onto the grain normal. No extra procedural
albedo evaluation or separate color owner. Native/base state 2 only for
eligible fragments, state 1 otherwise. Candidate state 1 only for an
actual complete grain hit, state 0 otherwise; the latter retains ordinary
occluding depth. Native centre and candidate metadata depth matches the
shader's depth output. Vertex sources are unchanged except for the
already existing homogeneous crop on replay passes.

## Scope / limitations

These are staged source permutations and packing helpers, NOT live
Renderer3D/Clipmap pipeline registration. Existing main terrain and
6c1 occluder replay remain unchanged. No new eligibility or tile demand
is published by production. Host must validate the palette, bind the
matching U5/U6, select and retain the actual main analytic mode before
replay, prewarm all required variants, use original projection/ray
parameters and account for U6 capability. Do not mix ordinary main
depth with analytic native-centre metadata.

Mixed, rotated, scaled, detiled, sloped and far/default charts retain
ordinary material/depth. Baked normal/height substrate and already
displaced base require canonical composite/residual height contracts.
Grain-local pigment, native continuous/mixed relief, demand admission,
production scratch ownership, visibility across complete scenes,
large-world/submicron precision, GI/SSR/shadows/temporal consistency,
Studio/MCP and actual GPU acceptance remain pending.

## Verification

Executed 32 source permutations from the repository's fetched literal
shader sources. Independently translated the actual C++ string splice
bodies into JS and verified replacement cardinality, unchanged selected
vertex source, canonical U6, per-fragment control admission, native/base/
candidate state and depth output. The first translation attempt failed
on an unconverted C++ std::string::npos token; corrected the JS oracle
and reran all 32 successfully. This was source generation verification,
NOT C++ compilation, shader compilation, CTest or GPU rendering.
Added native regression source; NOT RUN. Git access from the container
failed DNS (Could not resolve host: github.com); commits via authenticated
GitHub connector. Catalog check and feature gates NOT RUN.

Mac commands after source integration, not executed here:

```bash
git fetch origin
git switch integration/terraweave-macro-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -DAIVERSE_BUILD_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-macro --target aiverse_geometry_clipmap_gpu_test aiverse_macro_gpu_screen_tests -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -R '^(geometry_clipmap_gpu_contract|macro_gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: stage 6c2b

Wire an explicitly gated native grain route into the actual main and all
replay phases, retaining exact selected pipeline and camera state;
preflight U6, attachment formats and all variants, and conservatively
collect eligible tile demand without reculling. Then add canonical
array/VT height substrate and mixed/detiled continuous/composite relief,
and only certify native terrain hits on actual matching rays. No main
merge before full native and visual acceptance.
