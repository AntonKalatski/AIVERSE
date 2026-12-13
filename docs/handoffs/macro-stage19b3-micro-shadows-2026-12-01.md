# MACRO Stage 19B3 — bounded directional micro-shadows

Branch: `feature/macro-microgeometry-20261130`; parent: `20ac702b19a9a8a1b26c12083da7007c4e2907e7`.

## State on entry
Stage 19A Metal gallery was reported PASS. No new compiler/native output
or Full-HD gallery archive supplied for 19B1/19B2. Do not mark the new
layouts or micro-shadow mode as hardware accepted.

## Delivered
Stage 19B3: opt-in grain.microShadowStrength [0,1], default zero, real short-range direct directional sunlight visibility over the same analytical upper-half ellipsoid/facet solids as layouts 1–3. Uses canonical hashed sites, actual receiver from the primary ray (base/substrate/grain), same height anchors and footprint fade; excludes winning grain ID, traces bounded positive interval with .002-cell bias, max 3-cell reach and 32 candidates, fades horizon cos .12–.25 and terminal range 2.5–3 cells, returns fully lit on incomplete candidate/anchor query. GLSL/MSL multiply existing direct sun shadow factor, not albedo, AO, depth, or ordinary ambient; subtractive lightmaps skipped. Existing U6 pigment.z, exact batch hash/equality, JSON/glTF/library/Studio inspector. CPU reference and native standalone/anchored depth and colour oracles, no-sun identity, repeat/local/STRATA parity, additional Full-HD shadow on/off pairs and evidence markers. No new mesh, texture, ABI size, persistent objects, or claim of global AO, point-light microshadows, substrate occlusion, area-light penumbra, measured performance, or physical GPU PASS. 19B1–3 native compile/run pending.

## Geometry and lighting
Trace from the actual primary receiver along the directional sun vector
in the calibrated chart. The secondary ray uses local fractional cells,
the same grain hash and density, diameter/aspect/rotation, faded height,
and the same sampled substrate centre for anchored grains. Intersect the
positive ray interval against each grain's upper half and all five
planes for layout3. Exclude the receiver grain's canonical ID to avoid
self acne. The nearest occluder controls direct-sun attenuation; smooth
fade near the horizon and at the finite ray range. Unsupported primary
geometry/view/footprint or incomplete secondary query keeps ordinary
lighting. No secondary depth write, albedo edits or global AO.
Do not conflate this with shadows cast by continuous height ridges,
inter-object shadow maps or local point/spot lights.

## Public material contract
Existing version-1 JSON profile accepts numeric
`aiverseMacro.grain.microShadowStrength` in [0,1], default 0.
The existing 112-byte analytical uniform uses pigment.z. Studio material
inspector supports the new numeric field. Material hashing includes the
strength even when procedural colour is disabled. Layout1–3 remain valid.
No source/height rebake on a shadow-only edit.

## Native tests
- CPU reference: interval entry, upper-half and facet clipping, finite
  range, known blocker, zero and half strength, horizon, own-ID, anchor
  failure, footprint fallback, deterministic repeat and batch identity.
- Shader source and optional GLSL/SPIR-V compile tests.
- Standalone/composite matched raking light on/off with identical HDR
  alpha and depth, per-channel no-brightening oracle, actual darkening,
  no-sun identity, local replay, repeat and exact portable STRATA parity.
- Full-HD gallery: 12 shadowed layout3 captures against corresponding
  unshadowed layout3, exact depth, no unsupported grazing change and
  positive darkening in the raking oblique views. 76 rendered PNGs,
  20 sources, four CSVs. Preserve earlier gates.

## Mac targeted acceptance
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
tar -czf "$BUILD/macro-gallery-microshadow-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
echo "PASS: $BUILD/macro-gallery-microshadow-review.tar.gz"
BASH
```

## Limitations
No source compile, shader compile or GPU execution in this authoring turn.
No continuous-substrate self-shadowing, global AO, point/spot micro-shadows,
area-light soft shadows, silhouettes outside source coverage, or temporal
quality claim. Cost is bounded per resolved primary pixel, not measured.
The CPU reference and native fixture are authored, not yet verified.
Layout 2/3, full focused Studio, visual gallery, performance, Vulkan and
merge gates remain open. No main merge; release_ready=false.

## Changed paths
- `engine/render/MacroMaterialBlock.h`
- `engine/render/MacroMaterial.h`
- `engine/render/MacroMaterialAuthoring.h`
- `engine/render/Macro.cpp`
- `engine/render/MacroAnalytic.h`
- `engine/render/MacroMicroShadow.h`
- `engine/render/GpuMaterialState.h`
- `engine/render/MacroAnalyticShaders.h`
- `engine/render/MacroCompositeShaders.h`
- `engine/render/MacroReliefShaders.h`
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
- `docs/handoffs/macro-stage19b3-micro-shadows-2026-12-01.md`
