# MACRO Stage 19B8b1 — native receiver MRT

Branch: `feature/macro-microgeometry-20261130`; parent: `a89af24ae49e70076a52b4be47111d8564bb9b42`.

## State on entry
Stage 19B8a source-integrated lossless receiver history and early/adaptive replay admission. Native evidence for the 19B sequence still not supplied.

## Delivered
Stage 19B8b1: experimental native receiver MRT (AIVERSE_MACRO_TEMPORAL_RECEIVERS=1 plus AIVERSE_MACRO_TEMPORAL_MRT=1). Homogeneous RGBA16F scene colour and compact current receiver metadata share the actual native depth attachment and the original sorted opaque direct geometry sequence. The fragment-only permutation leaves vertex source and PBR colour expressions unchanged, writes exact packed depth/owner at every return, retains programmable depth only for modes 2–4 and ordinary fixed-function depth for 0/1. Preflight every supported source and permutation; preserve checked source order/ranges, commit actual command provenance only after complete encoding. On partial failure clear native colour/depth and continue normal renderer then legacy replay; no partial receiver publication. PRISMA same size-cache role switches raw FP32 replay vs compact FP16 native MRT with fenced retirement; temporal store/resolve decode the current format and keep prior history interoperable. Isolated rigid fast path still bypasses both. Initial gate: complete model-only rigid opaque direct scene, authored tier caps, no instancing/MDI/GPU selection/auto detail/geometry clusters/conflicting G-buffer or custom passes. No separate geometry replay on successful native path; one extra attachment, existing receiver history store retained. At Full HD current+prior compact metadata and HDR ping-pong total 63.28 MiB (known image bytes, not total VRAM), vs 79.10 for compact-history replay. Shader source tests for modes 0–4 and native mixed motion HDR/depth/owner parity plus fallback/format transition fixtures authored. Compile, native GPU, catalog and visual acceptance NOT RUN.

## Memory
At 1920x1080 native MRT current metadata = 16,588,800 bytes, previous receiver history = 16,588,800 bytes, existing two HDR history textures = 33,177,600 bytes. Sum 66,355,200 bytes (63.28 MiB), excluding actual scene, depth/scratch, pending retirement, and driver allocations. Same cached current-role format switch may temporarily retain old in-flight textures.

## Verification authored
Fragment-only source injection for all modes, unchanged vertex, ordinary/analytic depth semantics, optional GLSL/SPIR-V compile checks in existing fixture. Real native mixed two-owner motion, raw versus compact current readback, depth and HDR parity against replay at matching poses, history use, instancing-enabled replay fallback and format switch. Existing strict evidence parser requires new marker. No tests run in this connector turn.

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
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_tests aiverse_macro_scene_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_appearance_shader_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_reference|macro_scene|macro_analytic|macro_material|macro_appearance_shaders|macro_renderer_materials(_pooled)?_metal|macro_renderer_gallery_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
```

## Limitations
No source build, shader compile, native GPU, readback or timing run in this connector workflow. Explicitly limited to certified direct-only, authored-tier, native 1:1 rigid model scenes. Instanced/MDI/auto detail use old replay where supported; STRATA GPU-selected and non-model occluders remain unadmitted. No arbitrary scene coverage, no proof of GPU acceleration or flicker reduction. Next: extend native MRT to actual instanced/batched selected members with per-instance identity and no changed selection, then full 19B native acceptance. No main merge; release_ready=false.

## Changed paths
- `engine/render/MacroTemporalReceivers.h`
- `engine/render/MacroTileModelShaders.h`
- `engine/render/MacroTileMeshShaders.h`
- `engine/render/PrismaMacroReceiverShaders.h`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/Prisma.h`
- `engine/render/Prisma.cpp`
- `tests/render/macro_appearance_shaders.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b8b1-native-receiver-mrt-2026-12-01.md`
