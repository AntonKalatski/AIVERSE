# MACRO Stage 19B4 — bounded packed faceted grains

Branch: `feature/macro-microgeometry-20261130`; parent: `e10d301e6d007ac7c3912580bb8b17918a96c72a`.

## State on entry
19A gallery reported PASS; 19B1–3 compile/GPU acceptance pending.

## Delivered
Stage 19B4 adds opt-in grain.layoutVersion=4: size-biased radius sampling t*(2-t), same deterministic orientation and facet clipping, and center sampling inside the exact rotated ellipse's per-axis projected extent. For maxDiameter<=cellMetres, footprints are confined to canonical cells, with no projected overlap. One site per cell; density holes, aspect and height remain authored. CPU primary and micro-shadow rays share material grain geometry; GLSL/MSL use identical radius and packed-jitter helpers before substrate anchors. No new mesh, persistent sites, buffer bytes, extra candidates, or true global close-packing claim. Native tests and 12 Full-HD layout4 comparisons authored; source build, GPU acceptance and visual quality NOT RUN.

## Tests authored
CPU material parsing, invalid extent, deterministic projected containment including negative canonical cells, pre-clipping ellipse area increase, primary center hit and micro-shadow query bounds; Studio native/web schema and shader-source checks. Dedicated/pooled native material comparison, anchored/standalone local replay, repeat, packed shadow no-brightening/depth oracle, exact STRATA frontier parity; 12 additional Full-HD layout4 captures/CSV and strict evidence marker checks. No execution in this authoring turn.

## Mac acceptance
```sh
set -euo pipefail
SRC=$BUILD_VOLUME/AIVERSE-macro-stage18b3b-clean
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18b3b-clean
cd "$SRC"
test -z "$(git status --porcelain)"
git fetch origin feature/macro-microgeometry-20261130
git checkout --detach FETCH_HEAD
cmake -S . -B "$BUILD" -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_reference|macro_analytic|macro_material|macro_renderer_materials(_pooled)?_metal|macro_renderer_gallery_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
tar -czf "$BUILD/macro-gallery-packed-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
```

## Limitations and next
No local compiler, shader compiler, native GPU, catalog or Studio test executed in this authoring turn. Full-HD quality, density statistics after clipping, grazing quality, Vulkan and merge gates pending. No main merge; release_ready=false. Layout4 applies to live analytical grains, not a physical particle solver. The containment guarantee is for a canonical chart-plane ellipse, not inter-chart world-space collisions.

## Changed files
- `engine/render/MacroMaterialBlock.h`
- `engine/render/Macro.cpp`
- `engine/render/MacroMaterial.h`
- `engine/render/MacroAnalytic.h`
- `engine/render/MacroMicroShadow.h`
- `engine/render/MacroAnalyticShaders.h`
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
- `docs/handoffs/macro-stage19b4-packed-grains-2026-12-01.md`
