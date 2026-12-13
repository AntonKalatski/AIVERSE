# MACRO Stage 15C3d — ordinary ICB sources and deterministic focus

Branch: `feature/macro-microgeometry-20261130`.
Base: `2bec43a76dbc15358371212f0388fb38e564bb67`.
Terrain integration delegated at user's request. No TerraWeave files
modified. No merge to main.

## Delivered

- `MacroSelectedCommands.h`: ICB source replay is explicitly opt-in
  per recorded command, not inferred from a valid ICB token.
  `attachIcbSourceReplay` validates original GPU source slot/extent,
  disjoint argument handle, all possible authored near/far ranges,
  single instance, zero firstInstance and base vertex against the
  actual source buffers. Failure preserves the original token-only
  record. Replay preflight continues to reject unsupported ICB,
  while an admitted Metal member uses drawIndexedGpuIndirect with the
  original GPU-selected command buffer and byte offset.
- `Renderer3DModels.cpp`: record original source arguments only after
  actual ICB execution and for ordinary homogeneous material state,
  excluding per-command PBR/VT, virtual textures, graph, alpha coverage,
  fused MACRO and displaced source. No changes to the normal ICB
  submission, no GPU readback, new geometry, recull or LOD selection.
  The original token is provenance, not reused with the tile pipeline.
  Mixed supported model/Mesh/ordinary ICB scenes can take the
  experimental path in source. Other ICB material modes fail closed.
- `ScreenTileOrder`: optional CentreFirst ordering by descending
  existing priority, exact squared integer distance of clipped tile
  centre to viewport centre, then tile ID. The automatic renderer-owned
  path uses it; default external/diagnostic ordering remains Scanline.
  Same demands and budgets yield identical order across input order.
  No temporal image history or additional GPU allocation introduced.
- Repository fixtures added for valid and invalid ICB source alternatives,
  exact single-draw offset, Metal-only admission, focus ordering,
  clipping, priority and deterministic input permutation.
- Documentation and existing MACRO skill updated.

## Commits

- `3ed663b3e4382bba03f43fe150f662202727cf82`, `3069194d652abeaf79b5d04d163915b8a0b2fa0c`:
  ICB source contract and renderer capture.
- `1a2a67514e77154fd1e26327b1108ef1e6e69d9d`, `4d7e93356feee83c0e124c7d9d2cc38f5d529977`,
  `a9d24f63489227c48f9b058d81db654e6acd86fc`, `b4a15ad93e3fa43c8f04a99b4e1810a742708997`:
  deterministic focus planner and renderer route.
- `0fc0060a4a575154196e366b2ca519de2ff412b7`, `2800c2b26acbfc188113ab60a834922c43fc967c`,
  `47c70e1804bb75e1d149d03f5388467aba468ae8`: repository fixtures.
- `8cb1ca60b2aa882c18c7418d022e5375589494bb`, `b96a8c11aa78f2d98b2c36c8140e601f9413d726`,
  `63bd8757cea01e8c029ed0ad87a3d44280937527`: docs and skill.

## Actual verification

Copied exact excerpts of repository code and verified FNV-1a:
- MacroScreenTiles.h extent/geometry excerpt: 1858 bytes, 2461186816.
- MacroScreenTiles.h demand/order/planner excerpt: 3657 bytes, 1686314713.
- MacroSelectedCommands.h owner/command/ICB admission excerpt:
  5592 bytes, 1467810842.

Executed in isolated Linux container with minimal stub for Gfx device
metadata and unused screen-grid helper:
```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c3d/check.cpp -o /tmp/macro15c3d/check
/tmp/macro15c3d/check
```
PASS: 4000 randomized demand sets, both order policies, original and
shuffled order (16000 plans), 61800 selected tiles compared against
a separate map/sorted-tuple oracle including clipped sizes, rates,
budget and accounting. 100000 randomized ICB source admission attempts,
14957 accepted and 85043 rejected, exact agreement with independent
bounds/capability predicate; failure preserved token-only record.
This does not execute selected draw replay or native GPU commands.
The repository recording fixture is authored but NOT RUN.
Full engine build, CTest, catalog check/generate, feature audit, native
Metal/Vulkan graphics and compute, actual ICB/PBR parity, visual
motion/zoom, performance and merge gate NOT RUN.

## Remaining

Continue MACRO independently of terrain integration. Next: stable
tile-rate/coverage under motion, bounded scratch throughput and actual
visual acceptance. The centre-first policy alone is not temporal
stability. Per-command ICB variants, arbitrary custom opaque coverage,
mixed-owner edges, material authoring/Studio and final hardware QA
remain gates. Do not treat the current source path as release-ready.

Focused commands in the configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```
