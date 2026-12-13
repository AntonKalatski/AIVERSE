# MACRO Stage 19B7b2a — native receiver identity producer

Branch: `feature/macro-microgeometry-20261130`; parent: `e94fe06a2de48ec4f1f50dae131328814123abe1`.

## State on entry
19B7b1 implements single-owner rigid depth reprojection; mixed scenes conservatively reject history. Stage 19B1–7b1 native compile/run evidence not supplied.

## Delivered
Stage 19B7b2a: opt-in native-centre temporal receiver producer (AIVERSE_MACRO_TEMPORAL_RECEIVERS=1). Reuse sealed actual main-opaque CPU-selected commands and existing MACRO native-centre model shader with identity crop. Rigid opaque model-only scene, up to 32 sources, <=1920x1080 pixels by area and <=32 Mi raster sites (conservative member*pixel budget); reject GPU-selected, custom, translucent, unsupported or incomplete sources and duplicate identities. PRISMA size cache owns one RGBA32F current metadata target (16 bytes/pixel), reuses scratch depth; no separate history texture. Metadata is replay depth, exact low/high owner words, ordinary/analytical route state. Synchronous PostFrame borrows frame-local owner->stable entity/node/model/primitive/range key, pose-free revision and world transform, tagged with exact view/fence/frame/extent and original native depth. CPU decoder checks coverage, two ULP native depth agreement, integral owner words and route; matching previous source compares stable key/revision, not transient owner. The production temporal resolver reports encoded publication only; previous pixel identity, local history rejection and multi-object GPU motion consumer remain pending. CPU contract tests and native two-owner readback/depth oracle authored. Build, native GPU, catalog and visual acceptance NOT RUN.

## Verification authored
CPU budget, duplicate keys/owners, invalid words, depth ULP/background rejection, stable lookup despite owner renumbering and displaced projection checks. Native current metadata readback on two visible model sources (analytical MACRO and ordinary PBR), matching actual D32 depth, moved source stable identity and opt-out without stale metadata. Parser requires successful new marker. No tests executed in this authoring turn.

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
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_scene_tests aiverse_macro_analytic_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_scene|macro_analytic|macro_renderer_materials(_pooled)?_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
```

## Limitations and next
Producer only. No local temporal acceptance, previous per-pixel ownership history, multiple-object velocity texture or actual native readback in this connector workflow. Coplanar ties, receiver precision and unsupported scene paths remain unproven. Extra full-size FP32 metadata only on opted-in supported scenes. Source table is borrowed during synchronous resolve; do not retain. PRISMA sole history owner. Stage 19B7b2b should wire previous ownership and per-receiver motion into canonical velocity and temporal resolve, with explicit disocclusion checks and bounded history bytes. No main merge; release_ready=false.

## Changed paths
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/Prisma.h`
- `engine/render/Prisma.cpp`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/render/MacroTemporalReceivers.h`
- `docs/handoffs/macro-stage19b7b2a-receiver-identity-2026-12-01.md`
