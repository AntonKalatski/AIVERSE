# MACRO Stage 19B8a — compact temporal history and adaptive replay admission

Branch: `feature/macro-microgeometry-20261130`; parent: `c5cf42d4865afdcbe7629584dddf34453c1bc168`.

## State on entry
19B7b2b source-integrated receiver-aware temporal resolve. No new native evidence for the 19B sequence.

## Delivered
Stage 19B8a: lossless compact receiver temporal history and early/adaptive replay admission. Preserve raw current native RGBA32F receiver metadata; replace only verified previous receiver history with RGBA16F storing three exact numeric integer chunks (11+11+10 bits of native D32) and 2*bounded owner+routeBit, zero invalid. No depth quantization or reliance on half NaN/subnormal payloads. Validate compact source IDs 1..32 and decode prior taps before existing owner/route/depth checks. Private metadata 8 B/px instead of 16; total camera-private history quota 24 B/px instead of 32. Existing certified exclusive rigid route bypasses full native replay even with multi-source opt-in. Before replay, reject unsupported output scale, local tile/raster SSAA, motion blur/DoF, quotas, live-view cap, preflight failure, unsupported capabilities and known adaptive memory pressure. Scoped GPU hysteresis counts only distinct fresh completed view queries: two samples >=1.25*authored target suspend extra replay, four <=0.8*target recover; no synthetic timing and no default enablement. Existing canonical fallback and fence-retirement preserved. CPU bit-roundtrip and governor tests, native actual half readback exact D32 bits, isolated bypass and quota fixtures authored; source build, shader compile, native GPU, catalog and visual acceptance NOT RUN.

## Memory contract
At 1920x1080, verified private receiver metadata goes from 33,177,600 bytes to 16,588,800 bytes (50% reduction). Canonical two HDR images stay 33,177,600 bytes; raw current FP32 metadata stays 33,177,600 bytes, size-shared. Combined known images 82,944,000 bytes instead of 99,532,800 bytes (79.10 versus 94.92 MiB). These are layout arithmetic, not measured VRAM. Four active owner cap and existing fence retirement remain.

## Verification authored
CPU IEEE-half integer roundtrip for boundary and 16,384 deterministic depth patterns, valid/invalid compact table and quota cases, distinct/fresh hysteresis tests. Native compact metadata readback compares exact current D32 bits and owner, preserves existing material-rejection cold-HDR equality, exclusive rigid motion bypass and quota rejection before replay. Evidence parser updated. No compilation or execution performed in this connector turn.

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

## Limitations and next
Raw replay remains FP32 and necessary in admitted mixed scenes. Not a measured GPU speedup, no native GPU/visual or source-build confirmation. No receiver-route enablement by default. Scope remains bounded model-only rigid sources; no GPU-selected/deformed/local-tile integration or general MRT path. Native subnormal/FTZ behavior, real scoped timing stability, motion-compensated visual quality and full 19B regression remain pending. Next optimize actual mixed-scene receiver generation (e.g. original colour/depth MRT where supported) without weakening ownership proof. No main merge; release_ready=false.

## Changed paths
- `engine/render/MacroTemporalReceivers.h`
- `engine/render/PrismaMacroReceiverShaders.h`
- `engine/render/Prisma.h`
- `engine/render/Prisma.cpp`
- `engine/render/Renderer3D.cpp`
- `engine/render/Renderer3DModels.cpp`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b8a-compact-temporal-history-2026-12-01.md`
