# MACRO Stage 15C3c1 — selected opaque command inventory and replay

Branch: `feature/macro-microgeometry-20261130`.
Base: `0e7e3aa9963dcfe8d2f343b4ec2d1c75510cda62`.
No merge to main.

## Delivered

- `MacroSelectedCommands.h`: bounded per-view selected opaque command
  inventory (65536 source members), separate model/mesh owner namespace,
  sealed completeness and explicit blockers. CPU cluster splits retain
  the same source-slot owner. No parallel LOD or visibility selection.
- `Renderer3D.h/.cpp/Models.cpp`: collect only actual encoded main opaque
  submissions when the existing callback is armed and PRISMA publishes
  the negotiated HDR target. Record mesh, direct/instanced, CPU MDI's
  actual packed command ranges and firstInstance, STRATA packet
  handle/count/stride, GPU-authored single arguments and ICB group
  token/member. The callback receives the sealed borrowed command span
  and scene-linear clear colour. Unrepresented custom opaque, mirror,
  outline, scene capture or surface MRT, invalid or truncated inventory
  suppresses the optional callback. Normal native path unchanged.
- `replaySelectedOpaqueCommands` validates the source and GPU argument
  ranges/capabilities before issuing actual indexed RHI calls. Split
  CPU instancing/MDI per source with exact selected range and baseVertex;
  reuse original GPU-authored single/STRATA arguments directly.
  ICB tokens are recorded but are not compatible material replay yet.
  Reject ICB at preflight. Charge worst-case indirect draws separately
  from raster and compute. `replaySelectedMacroTile` chains this submission
  through all three existing local raster passes; a compatible binder
  must provide the full original per-source and phase-specific shader
  state, without drawing or selecting different geometry.
- Added deterministic recording-RHI fixture to existing macro_gpu_screen
  target; documentation and existing skill updated.

## Commits

- `50d126aa5e07fa03a42d1170fec71b14dac759c2` inventory.
- `a42054b4950cd190403ba5f5e3d00e920b93f728`, `62d2f2aaf6e55560d2090476e1fe42991ec24719`,
  `d90c2c8366e1c3a476409d9aeace84138cabb56e` capture and renderer boundary.
- `0d1da5d4f2b21df150e0f4a97ae505068ca4f29d`, `8238ccd11d236c676b01ae1fea4876b83ac2d51c` geometry replay and three-pass chaining.
- `b5f86c21b603be2c9c4a9d905820c90b70bbb253` recording fixture.
- `608c336f34cfbe577a9804beec6cccf18bb6cd5c`, `b0f633004ab4b01020011e5ad37b9abcb6e79926`,
  `184ad63804be33108de60f838017e3512bbac5ff`, `adc8f18b45a5e31d5801875ddd99a55dcbd18dfd` ICB member and clear context.
- `d71879d6a2eee4686584cc9c30e995166314fc79`, `c0c75bf63d930734a2d09fbee37305284508d5d3` docs and skill.

## Actual verification

Copied exact repository `MacroSelectedCommands.h` at
`0d1da5d4f2b21df150e0f4a97ae505068ca4f29d`: 8045 bytes,
FNV-1a 4294661012 verified. Minimal isolated Gfx ABI stub and recording
device, not the full engine. Executed:
```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 -I/tmp/macro15c3c /tmp/macro15c3c/check.cpp -o /tmp/macro15c3c/check
/tmp/macro15c3c/check
```
PASS: 3000 randomized command ledgers, 121312 exact submitted records,
3146142 weighted draw attempts, 65536 record hard cap. Checked original
CPU ranges/individual instance calls, GPU buffer offsets and counts,
short-budget preflight, invalid owner, blockers, ICB rejection, GPU
range/capability, binder rejection and indirect encode failure.
Initial isolated test source needed explicit uint32_t RNG casts;
corrected and recompiled successfully. No engine build or native
device execution. Repository recording fixture added but NOT RUN.
Full CTest, catalog check/generate, feature audit, renderer captures,
Metal/Vulkan hardware execution, performance and Mac gate NOT RUN.

## Next / limitations

Stage 15C3c2: actual renderer-owned PBR/provenance binder for native,
base and candidate phases, preserving original projection, fragment
depth and all material state. Bind the exact source slot, not a second
selection. Add fence-safe scratch owner and automatic opt-in production
registration only for proven complete compatible scenes. ICB, custom
opaque/terrain, mirrors and MRT/SSR are explicit safe fallbacks until
their own exact replay support. No claim of automatic live-scene
composition, STRATA image parity, silhouette expansion, mixed-owner
depth composition or temporal stability.

Focused verification in existing configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_gpu_screen$' --output-on-failure
python3 tools/skills/catalog.py check
```
