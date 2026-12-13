# MACRO Stage 15C2b — exact tile raster attachment gather

Branch: `feature/macro-microgeometry-20261130`.
Starting point `0b011161da7e03e87c0735aed8819e9c8d210b14`.
Concurrent Stage 15C2a renderer-demand work retained; see
docs/handoffs/macro-stage15c2a-renderer-demands-2026-11-30.md.
Implementation, fixtures, docs and manifest through
`565c99fef5dbc03fc3ac0b64b0a73a96830ba74a`.

## Delivered
- MacroTileCapture.h: TileCaptureKey (actual GPU submission fence,
  nonzero view render epoch, viewport, tile and rate); exact CPU
  packTileRasterSample reference. Four borrowed textures per tile:
  source and candidate scene-linear colour plus RGBA32F metadata.
  Metadata stores depth01, low/high 16-bit halves of a uint32 surface
  owner and readiness/eligibility state. Zero owner is clear. Missing
  base invalidates the group; missing/invalid candidate preserves base.
- MacroTileCaptureShaders.h: Metal/Vulkan compute gather, integer texel
  addressing, explicit row orientation, 80-byte pixel-major output
  records compatible with existing stamped resolve.
- MacroGpuScreen.h/.cpp: optional capture pipeline in the existing
  GpuScreenEvaluator, shared lease and budget. Check current fence,
  matching view/tile/rate and orientation, dimensions and colour/metadata
  formats, unique borrowed textures, destination buffer capacity.
  dispatchCapturedTileResolve checks current capture identity and count
  before the existing rectangular resolve. Charge both operations.
  Host must retain all resources through actual completion or proven
  ordered reuse; no additional texture owner, persistent points or
  production CPU readback.
- tests/render/macro_gpu_screen_native.cpp: optional actual GPU fixture
  for uploaded RGBA32F patterns, capture->resolve, odd clipped edge and
  interior tiles, 2/4 rates, orientations and stale-key rejection.
  Fixture is not actual renderer visibility evidence.

## Commits
- `27acf6d37dcdd1523043f50004d7d6bf15f7641b`: manifest plan.
- `8b74848d9d1391c47c59cf635426c4fe9900c082`: exact capture interchange.
- `4ccefebd69fa5b8f2a2a3da09b8dda310b4c90e8`: compute kernels.
- `6abec4131994f51b22c0afa398c7a9ee0b15d125`, `6582cac2682e17c39f9adefca4f35a2edc6203b5`: shared owner integration.
- `76101bd18b8683316a1a892c08b30cbf0e85e211`, `32619ceeec327ffb9d8f24514a8546d6a42287e0`: checked consumption.
- `a601d92634b002bc1e048fe8203e6eb7aec1b3b0`: native fixture.
- `bd8586b1b03be547b14fab3b0a202bd314ca5612`, `15d7f0b0b8eecb0d9d58422ea6fe0cb96e1b5691`, `f734b588eb02af69913b737572892cf8f5918118`, `565c99fef5dbc03fc3ac0b64b0a73a96830ba74a`: docs, skill, roadmap, evidence.

## Actual verification
At source HEAD `6582cac2682e17c39f9adefca4f35a2edc6203b5` and
later concurrent `fe887ea1eb64f9cf8be9e95b5d236e1c8342ba4b`,
copied exact capture header (3818 bytes FNV-1a 3238607099),
GLSL capture kernel (2522 bytes FNV-1a 3002590982), tile header
(6617 bytes FNV-1a 1749011250) and resolve core (6874 bytes FNV-1a
4188089387). Hashes matched repository/source evidence. Minimal isolated
grid stub, not full engine. Commands actually executed:

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c2b/check.cpp -o /tmp/macro15c2b/check
/tmp/macro15c2b/check
python /tmp/macro15c2b/mesa.py
```

CPU PASS 123000 records, 18914 selected lanes, 37856 invalid base records.
Mesa llvmpipe 25.0.7-2 GL 4.5: exact compute logic with descriptor-set
and resolve push-constant declarations adapted for GL, real RGBA32F
texture uploads, direct SSBO gather->resolve (no intermediate CPU upload).
16 batches across 65x67/16384x16384 viewports, clipped/interior tiles,
2x/4x and both physical row orientations, malformed metadata, owner
mismatch, occluders, background and maximum global site address.
All 123000 80-byte records and 12300 48-byte output records matched CPU
byte-for-byte; excess workgroups preserved guard bytes. This is
software OpenGL compute, not Metal/Vulkan RHI or a rendered scene.

Full repository build and CTest, native fixture compilation/execution,
catalog/feature gates, hardware timing, captures and merged-tree Mac
gate NOT RUN. No main merge or release publication. Source branch
preserves concurrent Stage 15C2a work.

## Remaining
Stage 15C3: actual local raster attachment producer and composition
through Renderer3D/PRISMA scene owner. The new API does not replay
geometry, generate actual frontmost colour/provenance, run composite
grain rays at tile sites, or write a visible frame. Renderer must prove
same-ray coverage, original LOD selection, all ordinary occluders,
matching frame/view/projection and single-sample mip0 2D textures.
TextureInfo only checks dimensions and format. No claim of eliminated
flicker, silhouette expansion, STRATA parity or runtime speedup.

Optional Mac fixture (configured with AIVERSE_MACRO_GPU_TESTS=ON):
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_gpu_screen_metal$' --output-on-failure
```
