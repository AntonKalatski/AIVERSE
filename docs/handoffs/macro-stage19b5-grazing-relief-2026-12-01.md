# MACRO Stage 19B5 — bounded grazing-angle relief

Branch: `feature/macro-microgeometry-20261130`; parent: `2a41955b88b3c6c66f3c184a1ce43b39aa776537`.

## State on entry
Stage 19A gallery reported PASS; 19B1–4 compile, native GPU acceptance and visual review pending.

## Delivered
Stage 19B5 replaces the hard cos(view)>=0.6 gate with smoothstep(0.2,0.6,cos) for analytical grain layouts 1–4, continuous height, shared anchors and directional micro-shadows. Angular fade scales the height field and shading weight, not a truncated ray. Conservative L1 travel limits: 60 height texels, plus an 8-grain-cell substrate reserve in composite; grain height <=0.5 cell and angle fade keep the combined sweep inside the existing 64-candidate guard. Layout1 uses swept enumeration below cos=0.6. Preserve hard caps, base depth and source coverage, no extra buffers, no temporal or silhouette claim. Front-facing ordinary materials are unchanged where travel caps are inactive; unusually high relief can now be scaled even above cos=0.6 rather than returning an incomplete result. Five Full-HD poses per material, including active grazing yaw 1.14 and inactive horizon yaw 1.42; 25 base/auto pairs, 45 layout comparisons, 15 micro-shadow comparisons. CPU/source/evidence tests authored; compile, native GPU, catalog and visual acceptance NOT RUN.

## Verification authored
CPU tests for angular endpoints, all four layouts at cos=0.42, matching primary hit height, secondary visibility bounds, horizon identity, constant-height analytic root and dense height DDA stress. Revised former oversized composite query test: complete reduced field and same substrate anchors instead of partial fallback; explicit one-cell exhaustion remains covered. Shader source assertions, five-pose native gallery for each of five materials with real HDR/depth and coverage invariants, parser fixtures for active grazing and missing horizon. Prior 31-pose zoom and local/STRATA tests remain. No test execution in this authoring turn.

## Mac targeted acceptance
```sh
set -euo pipefail
SRC=$BUILD_VOLUME/AIVERSE-macro-stage18b3b-clean
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18b3b-clean
cd "$SRC"
test -z "$(git status --porcelain)"
git fetch origin feature/macro-microgeometry-20261130
git checkout --detach FETCH_HEAD
cmake -S . -B "$BUILD" -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_tests aiverse_macro_scene_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_reference|macro_scene|macro_analytic|macro_material|macro_renderer_materials(_pooled)?_metal|macro_renderer_gallery_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
tar -czf "$BUILD/macro-gallery-grazing-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
```

## Limitations
No compiler or GPU in the connector workflow. No proof of temporal quality or true mesh silhouettes. Angle/budget attenuation is a deliberate view-dependent approximation. Individual pixels may change visible grain identity, and source precision/coverage guards can still cause fallback. No main merge; release_ready=false.

## Changed paths
- `engine/render/MacroAnalytic.h`
- `engine/render/MacroMicroShadow.h`
- `engine/render/MacroAnalyticShaders.h`
- `engine/render/MacroReliefRay.h`
- `engine/render/MacroReliefShaders.h`
- `engine/render/MacroComposite.h`
- `engine/render/MacroCompositeShaders.h`
- `tests/render/macro_analytic.cpp`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/render/MacroReliefVisibility.h`
- `docs/handoffs/macro-stage19b5-grazing-relief-2026-12-01.md`
