# MACRO Stage 15C3b — cropped native-centre raster replay

Branch: `feature/macro-microgeometry-20261130`.
Base: `e9f0c3dc928101658bb0f32537c694497c5c730d` (Stage 15C3a source;
concurrent Stage 15C3a documentation and evidence retained).
No main merge or release publication.

## Delivered

- `GpuNativeTileTarget` accepts a clipped native-centre RGBA32F tile with
  independent physical row orientation. Legacy full-viewport metadata is
  unchanged. Composition kernels read centre provenance at the local
  native pixel, then store only the admitted colour in the native scene
  coordinate. Native metadata now needs at most 16 KiB logical colour
  storage per 32x32 tile, not a viewport-sized RGBA32F image.
- `MacroTileReplay.h`: `TileReplayResources`, `TileReplayBudget`,
  `TileReplayContext`, `TileReplayPhase`, `tileReplayMetadata` and
  `replayMacroTile`. The latter encodes three actual offscreen RHI
  render-target passes: rate-1 native-centre metadata and scratch depth,
  rate-2/4 base colour/metadata MRT and scratch depth, rate-2/4 candidate
  colour/metadata MRT with cleared scratch depth. The callback supplies
  complete selected scene commands and compatible shaders. The helper
  executes capture -> resolve -> guarded colour composition only after
  all three raster encodes succeed.
- All scratch attachments and buffers are borrowed from the host, with
  explicit no-alias checks against the native scene, exact dimensions and
  formats, bounded per-tile record sizes, current fence/epoch key,
  independent raster-site/pass and compute budgets. A failed draw callback
  closes the active raster pass and does not encode composition. Retain
  all resources through actual completion or proven ordered reuse,
  including partial failures. Native scene depth never changes.
- Recording RHI fixture checks pass/dispatch ordering, clipped tiles,
  resource alias rejection, stale fence, budget exhaustion, partial replay
  and clear semantics. Native texture-pattern fixture now covers cropped
  metadata and orientation; large Vulkan sample readback is split into
  <=64 KiB ranges (fixture only).

## Source commits

- `092d34ccb40a084649562477b2d46635d3ff0e00`, `03265ed9252bc8ec97953787a925aed72be740d5`,
  `85ae4a60a797613a2201292e9286675ab8fb5c3b`: local native metadata and GPU dispatch.
- `20bda66964f9c0fbec3adea6b7f91267a00b1281`: three-pass borrowed raster producer.
- `43a545bc7464ec63c374a3694101af56f846aaf3`, `c9ce2bb3fdf466a1a62da2f34ae6c918d9cef3fb`,
  `68989b2d63cf79bc7db5233ec8df34066808be11`: fixtures and readback limits.
- `06cd4f47b802a4f34afe5fc84f8d646ba87455f2`, `f0ba0a4841cbbb2dd2fb1727fa3f3031c49ddcbe`: docs and skill.

## Actual verification

Copied exact GLSL composition source, 2623 bytes, FNV-1a 231208198
(repository source at `03265ed9252bc8ec97953787a925aed72be740d5`).
Hash checked before adaptation. Executed `python /tmp/macro15c3b/test.py`
in an isolated Linux container on Mesa llvmpipe 25.0.7-2, OpenGL 4.5
core (descriptor set qualifiers removed only). Actual RGBA16F storage
image and RGBA32F metadata texture, SSBO records and uniform block.
36 batches across 2x/4x, 65x67 and 37x49, interior/clipped tiles,
full/local metadata, both scene and metadata row orientations, owner
mismatch, noneligible centre, wrong global site, incomplete samples,
missing coverage and nonfinite fields. Extra workgroups included.
PASS: 126276 whole-scene pixels checked, 2436 expected writes,
123840 untouched pixels exact. This is the composition kernel with
prepared records, not native Metal/Vulkan RHI, actual renderer raster
replay, or proof of scene visibility. C++ recording/native fixtures
were added but have NOT been compiled or run. Full repository build,
CTest, catalog check, feature audit, timing/capture and Mac gate
NOT RUN.

## Next / remaining gates

Stage 15C3c: production selected-command replay for Renderer3D and exact
PBR shader output permutations. Preserve original LOD0/STRATA selection,
instances, draw identity, alpha/discard, camera projection and all
ordinary/custom opaque occluders. Add stable view-local owner tokens
and actual scratch resource acquisition/retirement to the existing
renderer lifetime. Do not register a partial replay as complete.
The current three-pass helper accepts a draw callback but does not
automatically supply these scene commands/shaders. The production hook
remains disabled without registration. No mixed-owner edge resolve,
silhouette expansion, per-sample depth write, temporal/SSR/GI parity
or performance claim.

Focused commands in the existing BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen|gpu_screen_metal)$' --output-on-failure
python3 tools/skills/catalog.py check
```
The Metal target requires AIVERSE_MACRO_GPU_TESTS=ON.
