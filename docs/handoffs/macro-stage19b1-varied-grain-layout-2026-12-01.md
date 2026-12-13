# MACRO Stage 19B1 — varied analytical grain layout

Branch: `feature/macro-microgeometry-20261130`; parent: `9d44939a99c783829dac49a5de508f6892f75432`.

## User-reported Stage 19A
User-reported Stage 19A targeted Metal gallery PASS 1/1 at requested 9d44939a (7.52 s wall, 7.49 s test time, not measured GPU scope). All 20 matched Full-HD views completed; wood grazing covered 2073600, changed 2073577, nearer 0, backUlps 1. Evidence parser 8/8 OK (0.034 s), catalog 310 skills validated. The Full-HD archive has not been supplied; no visual-quality acceptance or Vulkan run claimed.

## Delivered
Stage 19B1: opt-in grain.layoutVersion=2 in existing v1 MACRO material, default 1 preserves legacy authored algorithm. Wider bounded jitter [.08,.92], independent height multiplier [.55,1], deterministic in-plane orientation from canonical cell hash; keep ellipsoid and material metric, stable IDs, positive depth bound, existing 64-candidate cap. Native U6 reserved keys.w, exact batch hash/equality, JSON/glTF/library and Studio inspector integration. CPU/source tests, native repeat/local/exact portable STRATA parity, additional Full-HD layout1/2 A/B captures for granular materials. Not blue noise, nonellipsoidal grains, anisotropic fibre BRDF, measured performance or visual quality signoff. New build/run NOT RUN.

The native material fixture covers the standalone layout2 shader without a height texture as well as the anchored composite and STRATA routes.

The layout remains a bounded stratified lattice with one candidate per
cell. Overlap is resolved by existing positive ray union, not additional
geometry or summed depth. Layout 1 keeps original hashes, placement,
height and axes. Layout 2 rotates ray into local axes and normal back
into the tangent chart; grain pigment uses the actual local axes.
The conservative swept window uses maximum authored radius and height;
reject an oversized window as a whole. Existing normal/height chart and
source ownership are unchanged. Studio field is granular-only; no schema
migration required for existing material JSON. No camera-specific seed.

## Targeted Mac run
```sh
bash <<'BASH'
set -euo pipefail
SRC=$BUILD_VOLUME/AIVERSE-macro-stage18b3b-clean
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18b3b-clean
cd "$SRC"
test -z "$(git status --porcelain)"
git fetch origin feature/macro-microgeometry-20261130
git checkout --detach FETCH_HEAD
test -z "$(git status --porcelain)"
cmake -S . -B "$BUILD" -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_reference|macro_analytic|macro_material|macro_renderer_materials(_pooled)?_metal|macro_renderer_gallery_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
tar -czf "$BUILD/macro-gallery-layout2-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
echo "PASS: $BUILD/macro-gallery-layout2-review.tar.gz"
BASH
```

Studio full focused acceptance (with --gallery) is a separate required
gate; it builds Studio native/web and runs the existing material schema
and patch tests. For review compare *_macro.png (layout 1) with
*_layout2.png and layout2.csv for sand/concrete/rust; wood/stone retain
continuous relief and do not need grain variation.

## Limitations
No source compile, shader compile or GPU execution in this authoring turn.
The new mode remains opt-in per material. The old layout is preserved
by construction, not yet revalidated on hardware. No claim of natural
packing, self-shadowing, nonellipsoidal shape, tilted 3D grains, numerical
performance improvement or full artist-quality acceptance. Need the
archive and actual native test evidence. Vulkan and final integration
remain pending. No main merge, release_ready=false.

## Changed paths
- `engine/render/MacroMaterialBlock.h`
- `engine/render/MacroMaterial.h`
- `engine/render/MacroMaterialAuthoring.h`
- `engine/render/MacroAppearanceShared.h`
- `engine/render/MacroAnalytic.h`
- `engine/render/MacroAnalyticShaders.h`
- `engine/render/MacroComposite.h`
- `engine/render/GpuMaterialState.h`
- `engine/render/Macro.cpp`
- `apps/studio-native/StudioMacroMaterialPatch.h`
- `apps/studio-native/tests/StudioMacroMaterialPatchTests.cpp`
- `apps/studio-web/src/panels/materialSchema.ts`
- `apps/studio-web/tests/materialSchema.test.mjs`
- `tests/render/macro_material.cpp`
- `tests/render/macro_analytic.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19a-material-gallery-2026-12-01.md`
- `docs/handoffs/macro-stage19b1-varied-grain-layout-2026-12-01.md`
