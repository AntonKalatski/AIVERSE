# MACRO Stage 15C3a — conservative native HDR composition boundary

Branch `feature/macro-microgeometry-20261130`; starting HEAD
`d7b3e1dcb375913cd0538b69f9bd1d5925c5979b` (Stage 15C2b).
Implementation, tests, docs and manifest through
`86a4c82d8544dcdb162ab1861ba9fb8ed87abb6b`.

## Delivered
- MacroTileComposition.h and MacroTileCompositionShaders.h: conservative
  CPU predicate and Metal/Vulkan compute. Only complete, fully covered,
  single-source-owner pixel groups with a selected MACRO lane and exact
  eligible native centre owner can replace scene-linear RGBA16F colour.
  Native centre metadata uses actual depth-tested RGBA32F provenance.
  Ordinary, stale, malformed, missing, background and mixed-owner pixels
  perform no store. No write to native scene depth.
- MacroGpuScreen.h/.cpp: checked captured resolve now retains source
  buffer and exact capture key; optional composition pipeline shares
  existing lease, budget and shutdown. Requires current submission fence,
  view epoch, canonical tile, dimensions, format, nonaliasing resources
  and sufficient buffers. Capture and resolve charge subsites; composition
  charges one native pixel per attempt. TextureInfo verifies extent and
  format, not texture dimension/mip/sample/owner provenance.
- Renderer3D.h/.cpp: register setMacroOpaqueTilePass after beginScene.
  Optional single-use callback runs after final opaque draws including
  mirrors and before transparency; receives view epoch, actual fence,
  current projection, native scene colour/read-only depth and tile plan.
  Resume original pass with colour and depth loaded. Clear registration on
  beginScene/discard. No callback on LDR, absent post target, diagnostic
  paths or empty plan.
- Prisma.h/.cpp, PrismaScreenLighting.h and LumaWeavePostProcess.h:
  negotiate optional storage usage on the existing HDR scene target,
  forward through existing wrappers, keep ordinary HDR on failed upgrade,
  retire replaced target by actual fence, skip whole-view SSAA. Storage
  capability cached per allocated scene target; no new scene owner.
- tests/render/macro_screen.cpp and macro_gpu_screen_native.cpp: CPU
  admission and optional actual RHI texture fixture with guard pixels,
  stale keys, source provenance and target alias rejection. Not compiled
  or run in the full repository.

## Verification actually executed
Exact MacroTileComposition.h copied to isolated harness: 1762 bytes,
FNV-1a 952447122, matching repository. Minimal ABI and existing resolve
validation stubs (not a complete engine checkout).
```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c3a/check.cpp -o /tmp/macro15c3a/check
/tmp/macro15c3a/check
python /tmp/macro15c3a/mesa.py
```
CPU PASS: 100000 randomized scenarios, 12529 accepted, 87471 rejected.
Exact GLSL composition kernel 2416 bytes, FNV-1a 2502257799; only
descriptor-set declaration adapted for OpenGL. Mesa llvmpipe 25.0.7-2,
GL 4.5 software compute: 96 batches, 6616 writes and 359336 preserved
pixels across full images; all expected values exact, both 2x/4x,
both physical row orientations, odd edge and interior rectangles,
extra workgroups and malformed provenance. Synthetic records and
textures, not renderer visibility or end-to-end capture acceptance.

Full repository build, CTest, native Metal/Vulkan fixture compilation
and execution, skill catalog/feature gates, real frame captures,
performance, merged-tree Mac gate NOT RUN. No main merge.

## Next — Stage 15C3b
Install actual raster/provenance producer, using same selected original
LOD, ordinary occluders (including terrain, cutouts, custom opaque and
mirror surfaces), correct alpha testing and native centre provenance.
Replay base and candidate at exact local crop sites; evaluate MACRO
grain/continuous height, then gather->resolve->compose in this boundary.
No approximate fabricated owner IDs or native metadata inferred from
subsites. Do not claim mixed-owner silhouette AA, depth-correct
transparency, STRATA parity, PRISMA temporal/SSR/GI parity, or a speedup
until tested. Native depth remains unchanged by this conservative path.

Focused Mac verification in configured build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen|gpu_screen_metal)$' --output-on-failure
python3 tools/skills/catalog.py check
```
