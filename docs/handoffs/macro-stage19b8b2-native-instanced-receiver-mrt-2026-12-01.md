# MACRO Stage 19B8b2 — native CPU-instanced receiver MRT

Branch: `feature/macro-microgeometry-20261130`; parent: `aaba65e25f0f487a8c016448a67b093432b12af6`.

## State on entry
Stage 19B8b1 implemented native compact MRT for direct non-instanced models; physical GPU acceptance for Stage 19B remains pending.

## Delivered
Stage 19B8b2: extend experimental native receiver MRT to actual CPU-instanced direct batches. Share the original sorted contiguous batch boundaries and instance limit with the ordinary renderer; certify exact geometry/ranges, rigid members and homogeneous material grouping, reject rather than regroup. The existing per-instance 144-byte U0 lod.z (unused when material palettes are excluded) transports exact compact owner IDs 1–32 through existing flat varyings; route is common per batch in U7. No new vertex outputs, mesh, texture, U0 stride, or per-instance GPU allocation. Preflight every source and native permutation, issue one checked indexed draw per original batch, publish one source/ordinal per member and actual batch/draw counters only after all batches succeed. Failure clears native colour/depth and returns to ordinary rendering/replay. MDI, GPU-selected ICB/STRATA, automatic detail, nonrigid or ambiguous geometry remain unadmitted. Source shader tests now cover 1 and 32 instances and existing GLSL/SPIR-V compile checks; native oracle authors real same-primitive/material two-instance HDR/depth and per-pixel stable owner parity against raw replay, independent motion, actual instance statistics and MDI fallback. New compile, GPU, performance and catalog results NOT RUN.

## Architecture
- Renderer3D shares one direct batch end function with ordinary and native paths. The transaction admits only complete inventories; every source must have a valid persistent key, rigid pose and exact base geometry, and members of a batch must share the original geometry/ranges/flags.
- A native batch binds the original CPU instance array, replacing only the unused palette lane with per-member compact owner. Native colour and actual D32 depth share the same render pass and metadata attachment. No expanded single draws in the successful native path.
- The source table remains per member and records the actual command instance count and ordinal. Counters are committed per actual batch only after success, with the original direct/instanced provenance kind.
- Existing camera-private packed history and fallback formats remain unchanged.

## Verification authored
- Source injection at AIVERSE_INST=1/32 for modes 0–4; no vertex source mutation, owner comes from flat instance lane, optional GLSL/SPIR-V compiler in existing test.
- Native two independently moving instances, same primitive/material, actual raw replay vs native MRT, both owners visible, stable source keys and revisions per covered pixel, HDR/depth parity, batch-count parity, prior-history reuse and MDI-enabled fallback.
- Strict evidence parser requires new marker; synthetic parser fixture updated.
- Structural edit anchors checked, but C++ build, shader compilation, Metal/Vulkan and catalog not executed in this connector turn.

## Mac targeted acceptance (after feature work)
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

## Remaining work
Admit actual CPU MDI commands without altering command grouping/firstInstance addressing; then GPU-selected STRATA and ICB need exact native selection and per-source identity, plus auto-detail and more heterogeneous opaque sources. Physical Metal/Vulkan and visual/performance acceptance for Stage 19B pending. No main merge.

## Changed paths
- `engine/render/MacroTileModelShaders.h`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3DModels.cpp`
- `tests/render/macro_appearance_shaders.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b8b2-native-instanced-receiver-mrt-2026-12-01.md`
