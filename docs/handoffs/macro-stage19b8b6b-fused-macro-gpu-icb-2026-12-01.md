# MACRO Stage 19B8b6b — fused GPU ICB material modes

Branch: `feature/macro-microgeometry-20261130`; parent: `d8702eebf3b84e7c1f824e402d9f044869cd4c2f`.

## State on entry
Stage 19B8b6a executed the existing Metal GPU-authored base-material ICB token inside native receiver MRT. Active fused MACRO materials were still excluded. Stage 19B GPU acceptance is pending.

## Delivered
Stage 19B8b6b: explicit AIVERSE_MACRO_GPU_ICB=1 enables homogeneous rigid built-in MACRO materials in the original Metal GPU-authored ICB route. Physical mode 1=colour, 2=grains, 3=height, 4=composite, retaining logical MACRO1–3. Existing GPU instance record and command token are unchanged. Shared exact material profile/normal/height/revision checks, fixed source ranges and live homogeneous resource ticket; no per-command PBR/VT, GPU LOD, automatic detail, graph or custom/deformed sources. Shader mode tag and shared U6 contract (48/112 bytes) enforce correct GPU-instance PBR argument variant. Height uses original resident linear RGBA8 chart at argument ID 26; explicit residency, no new textures. Native MRT preserves original token/member order, compact owner and actual physical mode. Source argument attachment for scratch provenance requires explicit fused certification and one fixed range; selected GPU receiver histories remain current-only. Protected consumed tokens cannot overwrite in-flight argument buffers on fallback. Real Metal fixture extended for all four modes, CPU/GPU ordinary/native HDR/D32 parity, actual token counters, owner and independent history checks, positive relief and disabled route. CPU ABI and source-provenance regressions plus strict evidence markers. Build, shader compiler, physical GPU and catalog NOT RUN.

## Architecture
- New opt-in `AIVERSE_MACRO_GPU_ICB=1` is separate from the existing GPU ICB flags and defaults off. Same-model, exact homogeneous rigid opaque PBR groups only; active materials cannot use per-command PBR or VT. The existing GPU compute selection and token own geometry/instance submission.
- One shared renderer certification checks frozen material snapshot, source geometry/material revisions, resident normal/height handles, current source ranges and transforms, live resource tickets and original instance order. Native MRT additionally certifies the owner mask; ordinary ICB is not limited to 32 sources.
- Physical GPU shader mode tag is a shared gfx ABI. Colour U6 is 48 bytes and analytical U6 is 112 bytes; GPU shader consumes the same parameter packing as CPU. Metal requires the PBR argument-buffer variant, GPU_INSTANCE_BUFFER, exact U6 size, and compatible texture/attachment state. Height/composite bind the live height image to ID 26 and declare fragment residency. No new GPU storage or changed instance stride.
- Normal and native MRT ICB use the same material permutation; native source mode and ordinary counters reflect the actual bound mode. Unsupported groups retain original fallback. Current-only source identity remains conservative; do not treat GPU selection as stable history.
- Certified fused ICB source replay can attach only one non-LOD original GPU argument. Native MRT executes original ICB token, not per-source direct replay. Protect token uniform/argument allocations after fused or native execution.

## Authored verification
- CPU shader mode parser/U6 size and malformed tag tests; source replay rejects uncertified fused and multi-alternative fused records. MSL source tests for all four GPU-instance modes and native metadata.
- Extend `macro_renderer_icb_metal` with actual four physical fused modes, CPU ordinary vs GPU ordinary vs native MRT HDR/D32 and mode/owner parity, temporal current-only pixel rejection, positive relief, opt-out.
- Evidence requires exactly one marker for each mode and aggregate success. Structural edit checks only. Native compilation, physical acceptance, catalog not run.

## Mac targeted acceptance (after features)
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
ctest --test-dir "$BUILD" -C Release -R '^(macro_reference|macro_scene|macro_analytic|macro_material|macro_appearance_shaders|macro_renderer_materials(_pooled)?_metal|macro_renderer_icb_metal|macro_renderer_gallery_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
```

## Remaining
Automatic screen detail in native MRT, GPU single route, heterogeneous/per-command ICB and GPU cut/LOD history identity remain unadmitted. No main merge or release-ready claim.

## Changed paths
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/MacroSelectedCommands.h`
- `engine/gfx/metal/GfxMetal.mm`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_gpu_screen.cpp`
- `tests/render/macro_appearance_shaders.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `CMakeLists.txt`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/gfx/GpuIcbMacroContract.h`
- `docs/handoffs/macro-stage19b8b6b-fused-macro-gpu-icb-2026-12-01.md`
