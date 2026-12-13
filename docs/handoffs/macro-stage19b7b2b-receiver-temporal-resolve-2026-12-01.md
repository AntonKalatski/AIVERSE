# MACRO Stage 19B7b2b — receiver-aware temporal resolve

Branch: `feature/macro-microgeometry-20261130`; parent: `91c3a5f5c179173905e78add8095a2046a37b6fb`.

## State on entry
Stage 19B7b2a implemented current receiver producer. No new native acceptance evidence for the 19B feature sequence.

## Delivered
Stage 19B7b2b: opt-in receiver-aware canonical HDR temporal resolve, no second colour history. One extra RGBA32F validated receiver history per admitted view (stable output grid, native D32 depth, exact previous owner words and route), written after use. CPU bounded mapping of up to 32 actual current/prior stable source keys and pose-free revisions to previous rigid receiver projections, independent of frame-local owner order. GPU reconstructs actual displaced native depth texel point, computes per-receiver velocity in the canonical resolve (not an exported motion texture), maps previous HDR taps to their prior owner words, rejects unknown/mismatched owner or route, out-of-bounds/background and prior FP32 depth mismatch. Current bilinear mixed-owner footprint rejects history; no jitter neighborhood depth rescue or cross-owner sharpening in this mode. Material/LOD revision change rejects only that source when remaining mappings valid. Same existing HDR colour ping-pong and per-view cut/resize/retirement, optional metadata stored after consumption; owner history included in memory accounting, total per-view history quota 32 B/px, <=4 live receiver histories. Native 1:1, no DoF/shutter blur/raster supersampling on this optional route, existing producer limits/flag and conservative fallback retained. CPU mapping/quota tests and native independent mixed rigid motion, actual local cold-HDR equality on edited source, view/cut/opt-out readback fixtures authored. Source build, shader compilation, GPU, catalog and visual acceptance NOT RUN.

## Validation authored
CPU stable lookup with renumbered tokens, local revision mismatch and quota tests. Native mixed two-source independent transform, changed source cold-HDR equality using real canonical history readbacks, previous receiver FP32 readbacks, seed/cut/view isolation and opt-out; parser rejects absent receiver history marker. Existing old canonical route tests remain off by default. No compilation or tests run in this connector turn.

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
```

## Limitations
Additional per-view RGBA32F history, <=4 active owners, existing size-shared raw metadata; pending retired bytes and actual VRAM not bounded by active cap. Current route is explicitly opt-in and limited to producer-certified opaque rigid model scenes, native 1:1, no local replay, motion blur or DoF. Depth/owner validation is not exact grain or coplanar tie identity. No exported motion texture for shutter blur, no proof of native colour stability, GPU speed or flicker reduction. Next: GPU acceptance and motion-compensated temporal quality measurement, then extend producer admission if justified. No main merge; release_ready=false.

## Changed paths
- `engine/render/Prisma.h`
- `engine/render/Prisma.cpp`
- `engine/render/MacroTemporalReceivers.h`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/render/PrismaMacroReceiverShaders.h`
- `docs/handoffs/macro-stage19b7b2b-receiver-temporal-resolve-2026-12-01.md`
