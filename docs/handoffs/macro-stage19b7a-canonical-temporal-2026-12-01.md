# MACRO Stage 19B7a — canonical temporal history admission

Branch: `feature/macro-microgeometry-20261130`; parent: `7a7f3a9916bd6bffba331700b0a44a60ba77a4ad`.

## State on entry
Stage 19A gallery reported PASS; 19B1–6 compile, hardware and visual acceptance pending.

## Delivered
Stage 19B7a: canonical PRISMA temporal integration for static MACRO surfaces. Track actual encoded main opaque MACRO members with a bounded order-independent CPU fingerprint of applied route, source geometry/material revisions, buffer/range identity, GPU material state and world transforms. Pass via PostFrame into the existing per-view TemporalView; reject canonical HDR history on changed membership, transform, tier, material, unknown GPU-selected frontier, deforming/overridden source or local replay. Suppress inaccurate base-plane rigid/cutout velocity overlays only for marked MACRO depth members while canonical temporal is requested, allowing the existing actual scene-depth camera reprojection instead. Existing camera cuts, depth/neighborhood/reactive confidence, history quotas and retirement remain authoritative. No extra history textures or per-grain allocations. Whole-view conservative rejection, not motion-compensated moving grain reprojection; existing FP16 history depth cannot certify microscopic receiver identity. CPU fingerprint tests and 12 native jittered temporal captures (pan, movement, material, tier, off, cut, interleaved views) with actual resolve/admission stats authored. Compile/native GPU/catalog/visual acceptance NOT RUN.

## Verification authored
CPU order independence, multiplicity, transform/material/route change, unknown and invalid states. Native canonical HDR temporal resolve with real jitter and current scene depth. Test sequence checks cold seed, static pan/return, interleaved view, moving and then stopped model, material seed edit, tier downgrade, MACRO off, camera cut; strict evidence marker. No GPU execution in this authoring turn.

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
No source build, shader compile, hardware acceptance, catalog check or visual comparison in this connector workflow. View-wide rejection while active moving MACRO, uncertain GPU selection or local replay; exact moving displaced motion vectors and per-pixel material/receiver provenance remain pending. The existing camera depth is FP16 in history alpha. No claim of subpixel depth precision or pixel-level flicker suppression. Existing non-MACRO temporal behavior unchanged by an empty stamp; no new legacy TAA or DLSS integration. No main merge; release_ready=false.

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
- `engine/render/MacroTemporalStamp.h`
- `docs/handoffs/macro-stage19b7a-canonical-temporal-2026-12-01.md`
