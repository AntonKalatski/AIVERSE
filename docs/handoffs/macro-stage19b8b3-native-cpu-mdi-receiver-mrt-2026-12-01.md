# MACRO Stage 19B8b3 — native CPU MDI receiver MRT

Branch: `feature/macro-microgeometry-20261130`; parent: `5db97f03309ad382e5baaac8f625740edbd46f78`.

## State on entry
Stage 19B8b2 enabled native direct and CPU-instanced MRT. Stage 19B physical acceptance pending.

## Delivered
Stage 19B8b3: native receiver MRT for one deterministic homogeneous same-Model CPU MDI group (max 32 members, actual primitive-run threshold, modes 0–2). The ordinary cache-miss and native paths share the ordered CPU command packer; exact firstInstance, instanceCount, vertex/index ranges and primitive order preserved. Native uses the existing snapshot-on-update indirect buffer and real RHI multi-draw submission, not per-source draws. Native receiver route is compiled as a literal, eliminating U7 and avoiding Metal buffer 8 conflict with ICB PBR argument textures. Metal admits only marked homogeneous RGBA16F two-target receiver permutations; stale U7 snapshots no longer overwrite the PBR fragment argument table. Complete transaction publishes per-member identity, actual indirect and instance counters after success; failure clears scene colour/depth then resumes original renderer/replay. Multi-group, cross-model, adaptive/palette/VT/height, GPU-selected paths remain fallback. Authored source checks and native 16-run/32-member mixed motion HDR/depth/owner/readback parity with actual MDI counters. Pooled Metal mandatory evidence; Vulkan capability-conditioned. Build/shader compile/Metal/Vulkan/catalog NOT RUN.

## Architecture and API
- No new public setting: existing AIVERSE_MACRO_TEMPORAL_RECEIVERS=1 plus AIVERSE_MACRO_TEMPORAL_MRT=1 and explicit CPU MDI.
- Restrict initial MDI admission to a single complete sorted group. Original material groups, instance limit, diagnostic cap, minimum primitive runs and manual MDI gate remain authoritative. Unsupported cases retain replay.
- Ordinary cache-miss layout and native MDI use one packModelIndirectCommands implementation. Native intentionally bypasses the layout cache (small bounded group). Every member is validated against the shared command. Bind U0 once, publish exact command + ordinal per member. No extra geometry replay on success.
- Native receiver metadata is derived from existing flat lod.z and a compile-time route. No additional uniform or vertex varying. Metal receiver ICB PBR fragment argument table owns buffer 8; protect it from stale slot-7 snapshots.
- GPU backend failure resumes original opaque render after clearing native targets. Publication and actual draw counters occur only for successful full transaction.

## Authored verification
- Shader source and optional GLSL/SPIR-V compile tests for 1/32 instance slots, 0–4 modes, literal route and U7 absence.
- Pooled Metal (CPU MDI explicitly enabled) and capable Vulkan: 16 primitive runs, two moving rigid copies, 32 sources, nonzero firstInstance, exact actual MDI/instance counts and per-pixel stable owner/depth/HDR parity vs ordinary MDI plus legacy replay. Compact history and motion mappings.
- Evidence parser requires actual MDI marker for pooled Metal, capability status for other cases.
- Source build, shader compile, native GPU, catalog and performance tests NOT RUN.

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

## Remaining
Generalize to multiple selected CPU MDI/direct groups and supported height argument ABI. Then GPU-selected ICB/STRATA need exact native command identity; auto-detail and heterogeneous opaque inventory remain unadmitted. No main merge; release-ready not claimed.

## Changed paths
- `engine/render/MacroTileModelShaders.h`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3DModels.cpp`
- `engine/gfx/metal/GfxMetal.mm`
- `tests/render/macro_appearance_shaders.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b8b3-native-cpu-mdi-receiver-mrt-2026-12-01.md`
