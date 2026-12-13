# MACRO Stage 19B8b6a — GPU ICB native base receivers

Branch: `feature/macro-microgeometry-20261130`; parent: `60af3ee74261f6cf0e371b7ab10d4b442d49ad86`.

## State on entry
Stage 19B8b5 added Vulkan GPU STRATA native receivers with current-only GPU cut identity. Existing Metal GPU ICB excludes active fused MACRO materials.

## Delivered
Stage 19B8b6a: first native Metal GPU-authored ICB receiver integration for existing homogeneous rigid opaque base-material groups beside analytical CPU MACRO surfaces. Preserve the actual GPU-encoded token prefix/member order, followed by the same sorted CPU routes; reject any unresolved GPU single, overlapping CPU batch, heterogeneous/graph/VT/material palette/LOD group or failed ticket. Pack unique compact owner in the existing CPU-authored GPU instance snapshot lod.z (144-byte stride) only for opted-in bounded views. Validate source commands and exact owner mask, execute the original GPU ICB with its GPU_INSTANCE_BUFFER native MRT PBR pipeline, never expand into per-source CPU draws. Metal rejects CPU/height permutations and missing owner masks; consumed native tokens cannot rewrite in-flight uniforms/arguments during fallback (ordinary renderer uses its existing failure route). GPU ICB sources are current-only; stable CPU MACRO receivers retain independent history. No new persistent GPU allocations. Authored CPU owner-lane tests and a separate explicit physical Metal fixture comparing actual ICB prefix HDR/depth, unique owner readback, mixed-history rejection and opt-out; mandatory evidence parser marker. Active MACRO materials themselves are still excluded from GPU ICB; fused grain/height modes, heterogeneous/per-command ICB, GPU single route, automatic detail and cut-history certification remain future work. Build, shader compiler, physical GPU and catalog NOT RUN.

## Architecture
- Native MRT planner keeps the ordinary GPU ICB prefix in the precise prepared group order, then walks the original CPU-sorted sequence. Group certification checks live homogeneous material ticket, exact member set/order, source world, original GPU argument ranges and owner mask. No GPU readback or extra dispatch.
- GPU compute encodes baseInstance as the command ordinal, and the original vertex shader reads the corresponding 144-byte instance record. lod.z carries the globally unique compact frame-local receiver owner; normal GPU PBR ignores it.
- Metal allows only marked native two-target RGBA16F base GPU-instance PBR pipeline with homogeneous resources and a validated owner snapshot. The original ICB is executed once; prevent rewriting native-consumed per-token buffers if a later draw aborts the transaction. Existing ordinary fallback resolves a refused token.
- Current-only sources use the separate frame-local identity domain from Stage 19B8b5. No unknown GPU history mappings. Canonical fallback remains conservative; stable CPU receivers continue to map.

## Authored verification
- CPU owner-lane validation (all 32, arbitrary order, duplicate, zero, out-of-range, fractional, NaN and malformed byte count).
- Separate `macro_renderer_icb_metal` CTest with explicit GPU ICB flags, existing production Renderer3D and PRISMA, one genuine 2-member GPU ICB plus stable CPU analytical receiver, exact submission counters and readback parity, current-only history and native opt-out.
- Evidence parser refuses missing/duplicate success markers.
- Source/manifest/structural checks only. Native build, compiler, physical acceptance, catalog not run.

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
Stage 19B8b6b must add the fused grain/colour/height material permutations to the original GPU ICB admission and homogeneous argument-table path, with explicit resource/PSO contracts. GPU singles and mixed per-command materials remain unadmitted. No main merge or release-ready claim.

## Changed paths
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3DModels.cpp`
- `engine/render/Renderer3D.cpp`
- `engine/gfx/metal/GfxMetal.mm`
- `tests/render/macro_scene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `CMakeLists.txt`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/gfx/GpuIcbReceiverOwners.h`
- `docs/handoffs/macro-stage19b8b6a-gpu-icb-native-receivers-2026-12-01.md`
