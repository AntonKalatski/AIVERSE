# MACRO Stage 19B8b5 — GPU-selected STRATA receiver MRT

Branch: `feature/macro-microgeometry-20261130`; parent: `0d456a513e1dd8813167e8aeb508823423784df5`.

## State on entry
Stage 19B8b4 integrated deterministic mixed CPU routes and height/composite MDI. Native Stage 19B GPU acceptance is pending.

## Delivered
Stage 19B8b5: extend native receiver MRT to Vulkan GPU-selected STRATA. Share the exact ordinary pass/pose/material/source-revision packet admission, borrow the existing guarded GPU-authored indirect buffer and capacity unchanged, and bind one original source instance with frame-local owner. Do not read back, reconstruct or reselect the GPU cut; validate command extent/budget and reject ambiguous CPU grouping of a packet. Commit actual GPU submission counters/provenance only after complete transaction; no estimated triangle count. GPU frontier identity is not stable geometry: mark its source current-only even if a persistent entity ID exists; allow transient ordinary sources in the same STRATA transaction as current-only. Stable ordinary receivers still map independently, but current-only sources never map in either temporal direction; canonical fallback remains uncertain. GeometryScene retains persistentId=0 and existing selector/lifetime ownership. Authored CPU mapping regressions and Vulkan real pooled metadata/guarded compute parent-to-leaf, native HDR/D32/owner parity, cold-colour rejection, stable neighbor history, and wrong-view fallback; asynchronous cut readback diagnostic only. Metal STRATA GPU draw not supported by existing route, GPU ICB/automatic detail and adaptive/cross-model CPU selection remain fallback. Build, shader compiler, physical GPU and catalog NOT RUN.

## Architecture
- Renderer3D shares one STRATA GPU packet admission predicate for native/ordinary passes. The native planner tests the packet before CPU MDI/direct batching, rejects ambiguous packet grouping, and uses the exact current-view guarded GPU indirect buffer. The original source Model, index pool and selector own resources through submission.
- No new mesh, GPU selector, command rewrite, readback dependency or persistent receiver allocation. Native metadata still uses compact RGBA16F and the existing per-instance owner. Candidate capacity is bounded; unknown actual triangle count remains unknown.
- ReceiverSourceKey has a separate frame-local domain and TemporalReceiverSource has explicit history eligibility. Current-only STRATA or transient members can be decoded against native D32 but cannot produce a prior mapping in either direction. A stable ordinary neighbor can reuse its own validated history; uncertain canonical history is rejected. No claim of stable GPU cut identity.
- Existing GeometryScene deliberately disables persistent renderer cache IDs for selected packets; leave that behavior unchanged. Current-frame owner does not become an ECS identity.

## Verification authored
- CPU receiver mapping tests reject current-only sources even with identical revisions and preserve other mapping rows.
- Vulkan native materials fixture uses real pooled source and metadata, guarded GPU compute selection, original GPU indirect submission, asynchronous diagnostic parent/leaf readback, native HDR/depth and packed owner checks, cold current-only color, independent stable neighbor history, and wrong-view fallback. Strict marker or explicit unsupported-capability status required.
- Existing CPU and Metal tests retained. Structural edit anchors checked; build, shader compile, GPU acceptance and catalog not executed.

## Acceptance (after feature work)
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
On a Vulkan-enabled desktop build of the same revision, build target `aiverse_macro_renderer_materials_vulkan` and run `ctest --test-dir "$BUILD" -C Release -R '^macro_renderer_materials_vulkan$' -V --output-on-failure --no-tests=error`. A capability-unavailable marker is not a GPU STRATA pass.

## Remaining
GPU-selected STRATA cut identity for temporal reuse requires additional GPU proof; current stage deliberately rejects those mappings. GPU-authored ICB and automatic detail MRT remain unadmitted. No main merge or release-ready claim.

## Changed paths
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/Renderer3D.cpp`
- `engine/render/MacroTemporalReceivers.h`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `CMakeLists.txt`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b8b5-gpu-strata-receiver-2026-12-01.md`
