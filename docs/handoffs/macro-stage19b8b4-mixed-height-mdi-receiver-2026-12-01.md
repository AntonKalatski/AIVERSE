# MACRO Stage 19B8b4 — mixed CPU groups and height MDI receiver MRT

Branch: `feature/macro-microgeometry-20261130`; parent: `8853fe6b7b1f1f080068407a795514cebc9a3f3a`.

## State on entry
Stage 19B8b3 enabled a single homogeneous CPU MDI group for modes 0–2. Native Stage 19B GPU acceptance is still pending.

## Delivered
Stage 19B8b4: native compact receiver MRT consumes a bounded ordered sequence of direct, CPU-instanced and same-Model CPU MDI groups. The ordinary and certified scans share exact compatibility predicates, group cap and primitive-run threshold; native preflight rejects any unsupported member/group without regrouping, and stages one immutable command list per MDI group. firstInstance is local to its original instance array; owner remains frame-local per source. Reuse snapshot-on-update indirect buffer with separate submissions, commit counters/source table only after complete encoding. Existing Metal PBR argument table now exposes resident height tex13 at ID 26 for modes 3/4, with mutually exclusive direct texture declaration, explicit fragment residency and mandatory PBR ICB pipeline. GPU-authored ICB refuses these CPU-only permutations. No extra texture/mesh, U0 stride or receiver-history change. Authored two-group 32-member height/composite case and 19-member mixed direct/instanced/composite MDI case, native HDR/D32/source/motion and actual submission-count oracles, strict capability-specific evidence. Adaptive/palette/VT/cross-model MDI, automatic detail, GPU-selected and nonrigid sources remain fallback. Build, shader compiler, Metal/Vulkan, performance and catalog NOT RUN.

## Architecture
- Renderer3D shares the ordinary MDI compatibility predicates and group limit with the native receiver planner, walks the original sorted order, and prepares one route and exact command vector per group. No speculative learning or change to ordinary visibility.
- Direct/instanced/MDI batches use the original member order and the actual per-group U0. Each group's firstInstance is local to its own array; source IDs remain globally unique within the bounded view. The optional transaction preflights every group, uses the existing fence/snapshot-managed command buffer, and clears/restores native attachments on failure.
- Mode 3/4 uses the actual resident height image in Metal PBR argument slot 26, with direct versus ICB declaration guarded at shader generation. No extra sampler, texture, U7 or new persistent allocation. Native GLSL is unchanged. GPU-generated ICB still not certified.
- Source table and real submission counters published only after full success. Multiple indirect groups account for each separate prefix overwrite. MDI-enabled views with no qualifying MDI retain the previous fallback.

## Verification authored
- Existing native shader source fixture updated for all five modes; verifies conditional height texture ABI and receiver marker.
- Existing homogeneous MDI fixture explicitly retains original primitive ranges and uses real uploaded normal image.
- New 32-source dual height/composite MDI groups and 19-source mixed direct/instanced/composite group; validates actual MDI/instance counts, per-pixel stable key/revision and native HDR/depth parity, two-frame motion and packed history.
- Strict evidence parser requires new marker for capable Vulkan and pooled Metal.
- Checked source edit anchors only. C++ compilation, shader compilation, physical GPU and catalog NOT RUN.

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

## Remaining
GPU-selected STRATA and ICB need exact native command identity, GPU-visible source ownership and compatible resource admission; auto detail and more heterogeneous opaque paths remain unadmitted. No main merge or release-ready claim.

## Changed paths
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/MacroReliefShaders.h`
- `engine/render/MacroCompositeShaders.h`
- `engine/render/MacroTileModelShaders.h`
- `engine/render/ModelShaders.h`
- `engine/gfx/metal/GfxMetal.mm`
- `tests/render/macro_appearance_shaders.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b8b4-mixed-height-mdi-receiver-2026-12-01.md`
