# MACRO Stage 19B7b1 — bounded rigid displaced-depth motion

Branch: `feature/macro-microgeometry-20261130`; parent: `8ace245540d3da76658efb861cf0a7cb57899285`.

## State on entry
Stage 19A gallery reported PASS; 19B1–7a compile and native hardware acceptance pending.

## Delivered
Stage 19B7b1 adds a bounded displaced-depth rigid motion route in canonical PRISMA. On a freshly cleared isolated scene attachment whose complete actual main-opaque command inventory consists only of one stable rigid MACRO node (up to 32 direct/canonical/CPU-MDI members), record a separate pose-free source/material/tier fingerprint and its rigid world matrix. Both prior and current proofs must match. Compose previous camera projection * previous world * inverse current world and use that same matrix for the existing actual depth-derived motion vectors and prior-depth validation. Suppress conflicting object overlays for this exclusive route and disable the jitter-only neighborhood depth rescue / previous sky acceptance during mapped motion. No new GPU texture, pass, shader ABI size or per-grain state. Moving isolated source retains history; mixed or uncertain scenes, local replay, scale/shear, material/LOD change and camera cut retain conservative rejection. CPU displaced-point transform oracle and native translated/rotated/mixed/interleaved-view admission fixtures authored; compile, GPU, catalog and visual acceptance NOT RUN.

## Verification authored
CPU reference verifies a displaced material point with nonzero local Z under translation and rotation; rejects nonrigid, nonfinite, changed membership, uncertain and unproven prior states. Production renderer fixture checks canonical temporal admission, moving translation/rotation/return, stationary reuse, two-source motion fallback, material and tier cuts, off, interleaved views and reset. Stats certify encoded admission only. Strict evidence parser updated.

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
No source build, shader compile, hardware run, motion texture readback, catalog validation or visual quality measurement in this connector workflow. The new path covers an exclusive single rigid node only. Multi-object motion, previous per-pixel source/primitive/grain identity, precise prior view-dependent intersections and local stale-history rejection remain pending. Current depth reconstruction and previous history use existing floating-point formats/tolerances. No new DLSS or legacy TAA integration. No main merge; release_ready=false.

## Changed paths
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/Prisma.h`
- `engine/render/Prisma.cpp`
- `engine/render/PrismaShaders.h`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/render/MacroRigidMotion.h`
- `docs/handoffs/macro-stage19b7b1-rigid-depth-motion-2026-12-01.md`
