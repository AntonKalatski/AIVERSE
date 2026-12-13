# TerraWeave Geometry Clipmap — stage 6c1 handoff

Integration branch: integration/terraweave-macro-20261130
Previous stage: c5d44a4bb68be2f3be03caddef1e1f422dcad1ec
Pinned original TerraWeave and MACRO source branches remain unchanged.
No main merge.

## Source commits

- db5ed60d021232da77ff08d838c4de96069661fc — MacroSelectedCommands.h: custom indexed opaque commands, disjoint source-owner namespace, binding ordinal and validation.
- 4cd3aa9aff6a39d909e7d65f305a812700e18324, a9c7b205f05b617d729a21b970a21dbca3c6fcaa — Renderer3D.h/.cpp: ordered replayable custom submission, actual command collection and bounded original U1 snapshots.
- 28e340adb6b7dbced9f8cc114234c89da07fd697 — Renderer3DModels.cpp: sealed current-view bind-only custom dispatch.
- d0844fd8f10032c024b9ddc20bd0fdc7d74f7594 — GeometryClipmapMacroReplayShaders.h: native-centre/MRT PBR occluder variants with canonical crop and metadata ABI.
- 3fd1ba8ecb0d3f3472274f72f0015f47e28f1b4b — GeometryClipmapGpuRenderer.h: record exact main draws and bind retained material/height state, prepare replay variants, fenced shutdown.
- 8e848482db6637e07999a0ce0614bc21e3f41b45, cb581cff8660bd515a188ce1e84442b4a851a8dc — GeometryClipmapMacroReplay.h and Renderer3D bridge: native per-source capture and replay registration.
- 3647ce760bb456edff36539935e08395f071f8ff, c1adf6a3e8f5673c1caacad0eb961897be39d039 — existing geometry_clipmap_gpu_contract and macro_gpu_screen test source.
- 1c833d36e82d4382af606471f965ccafd2032a06, 808148b34e9206ae8e639f92282dc06b56f86bbe, 008c452a513dbd2ff89d8da594bf2cf5259a0934, fbfd34b2529f28a24b5cabe99aa1911f4bbcb19a — docs and both skills.

## Architecture / API

CustomOpaque selected commands retain exact original index ranges and
disjoint nonzero view-local owners, shared across ranges of one logical
source. customOrdinal is a binding record, not surface identity.
Renderer3D::drawCustomOpaqueReplayable registers a main callback and
bind-only callback, preserving original opaque source order. Only actual
draws are recorded. Unknown custom sources, incomplete inventories,
unsupported models/ICB/mirrors/captures/MRT and all existing blockers
continue to prevent composition. Existing replaySelectedOpaqueCommands
owns the actual scratch draw submission.

Clipmap records original regular/masked/coalesced/seam index ranges,
U0 and selected direct/VT/far/appearance permutation. Two bounded
original sun frame U1 snapshots cover regular and seam draws.
Renderer3D::rebindCustomSunFrame validates current replay scope,
submission fence and shadow identity, rather than recalculating frame
lighting. Rebind the actual retained material/height/transition resources
and same VT route; no recull, new geometry, upload, or fallback route
selection during scratch binding.

GeometryClipmapGpuRenderer::prepareMacroReplay prewarms actual native-centre
RGBA32F and RGBA16F + RGBA32F MRT variants before the main draw, only for
HDR Metal/Vulkan and supported resources. The optional bridge registers
only when the existing MACRO callback is already armed. Failure keeps
ordinary terrain and its existing unknown-custom blocker. No automatic
production callback, scratch allocator, or native terrain tile demand.

The shared PBR replay shaders preserve original projection Z/W, geometry
heights, PBR inputs and full-view shadow sampling coordinates. U7 crops
only clip XY. Native/base metadata state 1 is ordinary terrain with
original owner/depth. Candidate pass writes ordinary occluding depth and
state 0 (missing candidate). Never mark terrain analytically eligible or
publish a fabricated hit. Existing native scene color/depth remain
unchanged for terrain itself. Complete compatible scenes may use the
terrain as an exact replay occluder for other eligible sources.

## Verification

Executed independent JavaScript source/algorithm checks against fetched
repository shader anchors:
- 32 regular/seam, direct/VT, near/far, appearance and native/MRT variants.
- 4536 clipped-tile coordinate comparisons.
- 196608 disjoint model/custom/mesh owner encodings.

Initial oracle incorrectly applied the vertex texture-slot replacement
after appending the fragment, causing two matching anchors. Corrected
the oracle ordering to match the actual source builder and reran
successfully. No claim of actual shader compilation or GPU execution.

Extended native regression source for exact ranges, U0 and ordinary
metadata, all three scratch phases, invalid range and namespace/budget
refusal. NOT RUN. Direct git ls-remote in current container failed
with "Could not resolve host: github.com". Source writes used the
authenticated repository connector. Full CMake, CTest, catalog/feature
gates, GLSL/MSL compilation and real Metal/Vulkan raster/visual and
performance acceptance NOT RUN.

Focused Mac build (not executed here):

```bash
git fetch origin
git switch integration/terraweave-macro-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-macro
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-macro --target aiverse_geometry_clipmap_gpu_test aiverse_macro_gpu_screen_tests -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -R '^(geometry_clipmap_gpu_contract|macro_gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: stage 6c2

Actual native terrain relief/microgeometry candidate, using canonical MACRO
normal/height/analytic/appearance contracts and actual per-fragment
mixed/detiled terrain controls. Enable eligibility/demand only when the
same-ray native and candidate paths are present. Preserve all ordinary
occluders and scene depth; no separate authored mesh. Host scratch
ownership, complete production registration, near/submicron chart
precision, GI/SSR/temporal parity, Studio/MCP and real GPU QA remain open.
