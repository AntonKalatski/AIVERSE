# MACRO Stage 19B6 — deterministic per-grain temporal prefilter

Branch: `feature/macro-microgeometry-20261130`; parent: `11dc7475b5d72d17128587ceb98bc40991bade7c`.

## State on entry
Stage 19A gallery reported PASS; 19B1–5 compile and native GPU acceptance pending.

## Delivered
Stage 19B6: deterministic temporal-stability prefilter. Use each grain's actual minor diameter and chart footprint for its height and shading visibility; the material maximum remains only a conservative trace envelope. Smoothly attenuate grain normal and pigment by the normalized clipped upper-half ray chord near a tangent hit. Depth remains the actual admitted nearest ray hit, not a blended or invented depth. Directional micro-shadow rays use the same per-grain height and filtered chord; strongest weighted blocker wins, no additive shadow or nearest-tangent masking. CPU and MSL/GLSL parity, stable hashed identities, existing 64/32 candidate limits, no new buffer/history, no ABI or material schema change. New CPU tests and nine-pose native subpixel pan/reverse capture plus CSV; adjacent-frame HDR differences are diagnostic, not measured flicker suppression. Compile, Metal/Vulkan, catalog and visual acceptance NOT RUN.

## Acceptance authored
CPU monotonic resolution and chord weights, thin grain disappearance and exact return, real bounded shadow interval. Shader source assertions and existing material, gallery, local replay, zoom and STRATA checks. Native nine-pose quarter-pixel translation with actual layout4 microshadows, matched base coverage/depth and finite HDR, exact reverse path, grain-motion.csv and required parser marker. No motion-quality threshold is claimed.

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
tar -czf "$BUILD/macro-gallery-prefilter-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
```

## Limitations
No compiler or GPU execution in this connector workflow. Stateless material prefilter, not history-based TAA. Near-tangent depth changes, overlap/disocclusion transitions, source seams and local tile transitions can still flicker. No visual or performance certification. Next: motion-compensated temporal acceptance and history integration if necessary; focused Metal/Vulkan acceptance before merge. No main merge; release_ready=false.

## Changed paths
- `engine/render/MacroAnalytic.h`
- `engine/render/MacroMicroShadow.h`
- `engine/render/MacroAnalyticShaders.h`
- `tests/render/macro_analytic.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b6-grain-prefilter-2026-12-01.md`
