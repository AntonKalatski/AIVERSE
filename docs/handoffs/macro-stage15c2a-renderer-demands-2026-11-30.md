# MACRO Stage 15C2a — renderer-owned conservative tile demand

Branch: `feature/macro-microgeometry-20261130`.
Base: `0b011161da7e03e87c0735aed8819e9c8d210b14` (Stage 15C1).
Stage 15C2a implementation, tests, docs and manifest through
`49a41aa0dca4e155b02ad9c2878015856fac51dc`.
At `3e8239b9053237747a840ae486c40a53057cbba1` current main
`aa9a389d2ba9c6621df6f8abe200630080fcb143` was an ancestor
(ahead 339, behind 0). Concurrent Stage 15C2b capture planning remains
in the branch; no force push, no main merge.

## Delivered
- MacroScreenDemand.h: conservative projection of selected primitive AABBs.
  Common homogeneous outside-plane rejection, full viewport on eye-plane
  crossing, one-pixel pad and clipped half-open rectangle. This is a
  demand estimate, not actual raster coverage.
- ScreenDemandCollector merges max priority/rate in sparse tile storage,
  caps projected regions and unique tiles at 65536, visits at 262144.
  Truncation is explicit; partial demand admission may depend on draw order.
  Reuse planScreenTiles rather than adding a second scheduler.
- Renderer3D.h/.cpp/.Models.cpp: opt-in beginMacroTileDemandCollection or
  AIVERSE_MACRO_TILE_DEMANDS=1; per-view reset on beginScene/discard.
  Actual depth permutation (mode 2/3/4) after direct/instanced, CPU MDI,
  accepted STRATA GPU-indexed and GPU-indirect command submission.
  No shader warmups, mode 1, auxiliary/shadow or later SSR replay.
  Material tier priority; mode 2/4 at tier 3 requests 4x4, otherwise 2x2.
  GPU indirect commands may emit zero triangles; no claim of completion.
  planMacroTiles available after main opaque encoding; stats expose limits.
- ScreenTileRasterView: clipped local raster dimensions and homogeneous
  scale/bias crop applied after existing vertex projection; tileRasterClip
  retains exact z/w and same-ray mapping to float precision. The live
  replay shader/occluder producer is not yet attached.
- tests/render/macro_screen.cpp covers clip conventions, invalid inputs,
  eye-plane fallback, deterministic merged demands, all caps, odd edge
  tiles, local crop and depth preservation. Docs and skill updated.

## Commits
- `7103a6b15043cbd59b3d95f47723f14a126f80fb`, `42132291a4ed0c405aabe514c58a2e97cc17b8a2`: plan and manifest.
- `9c041d557dcbdaa542f7389036bbe88ca4c99a1b`: projection and collector.
- `5bfceaa3d1b12b555cd3364f843f7e31a9eb5c1d`, `31c586e48c29bb553cc19de6c0e52a2820d365c9`, `c8e83b2ad8a1f23463f4c5464d97e86f0ce1d532`: renderer integration and lifetime reset.
- `b3d714be006cdba11688abdfb03440cf4ba28131`: tile crop.
- `d66943e39dfe16935ac137cb9bbac29747b0f9ca`, `fe887ea1eb64f9cf8be9e95b5d236e1c8342ba4b`, `703d3e57d6cd8af744761733649f581f021a78fc`, `3e8239b9053237747a840ae486c40a53057cbba1`: fixtures, projection cap and opt-in.
- `eba606d084287e56e79c6f09d2cecd366e80afd1`, `cbbe339c598f8b6313458659d6db08467d0a166f`, `49a41aa0dca4e155b02ad9c2878015856fac51dc`: documentation, skill, evidence.

## Actual verification
At `3e8239b9053237747a840ae486c40a53057cbba1` verified the exact
MacroScreenDemand.h (8511 bytes, FNV-1a 2528220089) against the copied
local header. Reused the previous exact tile/resolve core with minimal
math/grid stubs for this isolated test, not the full engine.

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c2a/check.cpp -o /tmp/macro15c2a/check
/tmp/macro15c2a/check
```

PASS: hard cap 65536 projected regions; 41020 odd viewport fixture sites.
PASS: 100000 projected AABBs (73608 outside, 10610 full viewport);
186487 sampled points inside the frustum all retained by the projected
rectangle; 3000 independent collector-plan comparisons with 532648
tile visits; 500000 local crop sites, max error 0.00174489 local raster
pixel, unchanged clip z/w. This is an isolated CPU numerical test, not a
proof of all clipping/raster/backend cases. Source inspection verified
all new draw-call collection and reset hooks. Full checkout/build,
repository CTest, actual Renderer3D and Metal/Vulkan execution, catalog
check, feature audit, captures, measured frame cost and merged-tree
Mac gate NOT RUN.

Suggested focused verification in the existing configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next / limitations
Stage 15C2b captures/gathers exact raster tile colour and provenance,
including all ordinary occluders, then feeds the existing checked
resolve. Use the same current view, original LOD selection and clip
crop; retain source depth and unchanged base for missing work. This
stage only collects conservative demands from encoded draws and
prepares the local projection; it does not yet create a local raster
pass, frontmost sample buffer or visible scene composition. Do not
combine this diagnostic with Stage 15B whole-view SSAA. No measured
performance claim, actual render capture, STRATA parity or temporal
flicker guarantee. Preserve the existing scene/PRISMA owners.
