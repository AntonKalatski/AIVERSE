# MACRO Stage 15D2 — current-frame spatial tile feather

Branch: `feature/macro-microgeometry-20261130`.
Base: `5e0e622caab5f3036d91e1cd5d8e76132fbd86e1`.
TerraWeave integration remains delegated; no terrain files changed.
No merge to main.

## Delivered

- `MacroTileFeather.h`: bounded CPU oracle, default radius 4 and max
  radius 8 native pixels. Smoothstep distance to the closest internal
  tile edge; viewport exterior edges do not fade. Radius zero retains
  the exact previous composition.
- `MacroTileFeatherShaders.h`: separate Metal/GLSL compute pass reads
  current scene-linear HDR through a sampled texture, copies immutable
  raw resolve records to distinct local output, and blends only the
  boundary region. Suppress the final store at zero weight or invalid
  border colour. Existing depth, owner, coverage, site and submission
  guards remain in the final compositor. No read/write image alias,
  old-frame colour, depth write, or persistent geometry.
- `GpuScreenEvaluator::initTileFeather`, optional
  `GpuNativeTileTarget::featherPixels` and `featheredPixels`.
  Verify resource separation, extents, key, generation and both compute
  budgets; failed feather encoding prevents final composition. Existing
  explicit API defaults to no feather. Replay helpers preflight distinct
  scratch records and account for four compute dispatches when enabled.
- `TileScratchPool` owns the extra buffer through its existing real
  fence contract, including partial allocation failure. Maximum
  additional logical storage is 48 KiB per slot / 384 KiB for eight
  slots. Renderer3D enables default four-pixel feather and charges
  one extra native pixel visit. Three raster passes and conservative
  two-job automatic submission cap unchanged.
- CPU, recording RHI and native texture-pattern fixtures updated.
  Native fixture checks exact FP16 transition colours, budget/alias
  refusal, original raw resolve records, and final HDR composition.

## Source commits

- `29325be69c7467a79dc03175b0f2254b81c20f43`, `d4c8ca1f2b39be65deadfc21e232127c95434d72`,
  `b7912552d5dc6d37a382c24beffabe68090d3cfd`: reference and shaders.
- `40305318fe7cdfa307ce8e5f3020b6254add6aab`, `451c34010073da564140a81c2143ae8a43af57ff`,
  `1230d27015fca9242b8f6ff7bac30237fc894c92`: target API and evaluator.
- `5a7d137f9f66057fab3e7a01004c982e96ef85ec`, `5e88ed61f79d77bcaa19d88d647519077d8a3891`,
  `f28a3ce9819e7d52c482795db6162aedc9283858`: replay, scratch ownership, renderer.
- `3cbdc7a3b99acc62b26b51241147ecb1920f93c3`, `599c86de8db4e4fe943219bbdf8c38f42e178492`,
  `afa81b7566493f7cc699b5bfd155b55d8f765604`: repository fixtures.

## Actual verification

Copied exact CPU header (953 bytes, FNV-1a 930788611) and GLSL
source (1632 bytes, FNV-1a 1988195979); hashes verified before execution.
The isolated local CPU check compiled and ran:

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15d2/check.cpp -o /tmp/macro15d2/check
/tmp/macro15d2/check
python /tmp/macro15d2/gpu.py
```

CPU PASS: 4000 randomized clipped tiles, 3581001 pixels compared to
an independent double-precision global-coordinate oracle; 361414 zero,
2193966 full, 1025621 blended; 12000 malformed cases rejected.

Actual OpenGL compute execution on Mesa 25.0.7-2, llvmpipe LLVM
19.1.7, GL 4.5 core. Only Vulkan descriptor set qualifiers removed.
RGBA16F sampled native texture, separate 48-byte structured SSBO
records and UBO. PASS: 248 batches, 198944 pixels, 25332 suppressed,
35904 blended, 137708 copied unchanged; raw input and guard records
preserved, output padding untouched. Cases include full/partial tiles,
both physical row orientations, radii 1/2/4/8 and invalid HDR colours.
This is isolated feather-kernel evidence, not execution of the full
renderer or the native Metal/Vulkan capture->resolve->composition chain.

Repository CPU/recording/native fixtures authored but NOT RUN.
Full engine build, CTest, catalog check/generate, feature audit, native
shader/RHI execution, actual motion/zoom captures, measured performance
and main merge NOT RUN.

## Remaining

All internal tile boundaries fade even if a neighbour is refined.
This limits visible discontinuity but may leave a native-colour band;
not temporal reprojection or proof of flicker-free images. Still need
native zoom/pan acceptance, adaptive scratch throughput and broader
material/Studio integration. Unsupported scene paths remain native.
Continue MACRO independently of the delegated TerraWeave integration.

Focused existing BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen|gpu_screen_metal)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Metal target requires AIVERSE_MACRO_GPU_TESTS=ON.
