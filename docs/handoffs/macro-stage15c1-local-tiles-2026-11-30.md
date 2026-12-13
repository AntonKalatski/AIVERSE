# MACRO Stage 15C1 — sparse local tile scheduler and exact rectangular resolve

Branch: `feature/macro-microgeometry-20261130`.
Base: `79a667c411767d3f00146e1080468cab55c06b83` (Stage 15B).
Implementation, tests, docs and manifest through
`d3f5e9d6fe17369dac862f113c9b4579aba88b8b`.
At implementation HEAD `0320d4feb72fd61c04abb7dd7762876699b12e11`,
current main `aa9a389d2ba9c6621df6f8abe200630080fcb143` was the merge
base (ahead 319, behind 0). No main merge or release publication.

## Delivered

- MacroScreenTiles.h: fixed 32x32 viewport tile identities, clipped edge
  extents, logical full-viewport grid descriptor per rate, exact local-to-
  global pixel/sample mapping. Host provides sparse tile demands, not
  fabricated visibility. Sort deterministically by priority/ID; merge
  duplicate priority and rate by max, downgrade whole 4x4 to 2x2 groups
  or skip to native when the budget cannot admit a complete tile.
  At most 65536 demands, 2048 jobs, 64 Mi sample budget (shared consumer
  may have less), 16384 input/1024 output records per full tile.
  O(D log D) planning; no scan/point allocation proportional to screen area.
- GpuScreenEvaluator::dispatchResolveTile and makeGpuScreenTileResolveParams:
  rectangular batches through the existing pipeline, lease, fence and
  shared sample/dispatch budget. Retain borrowed input/output to GPU
  completion. GpuScreenResolveParams is now 32 bytes; rowPixels=0
  retains the contiguous mode, positive means tile-row stride;
  viewportHeight and reserved zeros are checked. Submission adds
  rowPixels and viewportWidth. Existing 80-byte sample and 48-byte
  resolved record formats remain unchanged.
- MacroScreenResolveShaders.h: Metal/Vulkan compute reconstruct global
  pixel from tile-local index and validate global base/candidate IDs,
  depth and ownership using the existing resolve. Keep original input
  records and selected mask for per-sample depth; no averaged mixed depth.
- CPU, recording-device and optional native fixture coverage for
  deterministic planning, clipped edges, invalid tile descriptors, exact
  site identities, budgets, noncontiguous interior and clipped edge
  dispatch. Docs, skill, roadmap, manifest updated.

## Commits

- `48047e1a1152cae4a0382487c0aebdd24b32bd0d`, `0afba6fdd1a7e9ba3638cb6231bf896089f6029f`: roadmap and manifest.
- `62c653351d4f8ec29c496b4c6e06cee3f1561dfb`, `a5528ad16e5ca9971f96123291bcbd91dbcfafe7`: tile scheduler/addressing.
- `747e44031d3996eb5a0e19e24ad6eb9db69783fd`, `b434af84e6da5c843c97bbbde962d54afbb00254`, `6bcd7056d36ba2cb04d79e7a512ef17cc9ff3595`: shared rectangular GPU resolve.
- `aff323599a2ca27c3b833a8351788278f717e703`, `5db8ea8e53f119bb5dd90a6269cd1edff0cb1e79`, `0320d4feb72fd61c04abb7dd7762876699b12e11`: fixtures.
- `51ec8489fed2d01d9c152f9cafb822b9ef610e31`, `61c139781c8db642fc3cf323331e1726185d92c1`, `d3f5e9d6fe17369dac862f113c9b4579aba88b8b`: docs, skill and evidence.

## Actual verification

At `0320d4feb72fd61c04abb7dd7762876699b12e11`, exact
MacroScreenTiles.h (6617 bytes, FNV-1a 1749011250) and Vulkan resolve
compute source (3671 bytes, FNV-1a 378653332) matched repository text.

- Isolated C++ harness:
  `clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c/check.cpp -o /tmp/macro15c/check && /tmp/macro15c/check`.
  Exact tile header and previous exact resolve core, minimal host grid
  stub. PASS 10000 randomized plans with independent sorted map oracle,
  216411 selected jobs, 865644 global address comparisons and 61500
  resolve lanes; shuffled input, transactional invalid input, clipped
  tiles, maximum global sample ID UINT32_MAX.
- `python /tmp/macro15c/mesa.py`: EGL surfaceless Mesa 25.0.7-2
  llvmpipe GL 4.5, exact compute logic with Vulkan descriptor-set and
  push-constant declarations adapted to SSBO/UBO. Eight batches:
  65x67 and 16384x16384 viewports, interior and right/bottom tiles,
  2x/4x rates. PASS 6150 resolved 48-byte output records matched CPU
  reference byte-for-byte; excess workgroups did not modify guard bytes.
  Malformed base site, wrong candidate site and ineligible/background
  lane fixtures exercised. This is software GL compute, not actual
  Metal/Vulkan RHI or a rendered scene.
- Full repository checkout remains unavailable in this environment.
  Full CMake/CTest, native Metal/Vulkan, catalog generation/check,
  feature audit, measured frame cost, real scene captures and merged-tree
  Mac quick gate NOT RUN.

Suggested focused verification in the existing configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```
For the optional native target configure with AIVERSE_MACRO_GPU_TESTS=ON;
build aiverse_macro_gpu_screen_metal and run macro_gpu_screen_metal.

## Next / limitations

Stage 15C2: connect actual Renderer3D/STRATA visibility owner to sparse
tile demand generation and exact frontmost sample production (including
ordinary occluders), evaluate same-ray composite MACRO candidates,
then consume selected colour/depth within the existing scene owner.
Current implementation is the scheduler/addressing/resolve infrastructure,
NOT a live local producer or scene composite. A host must prove exact
same-ray coverage, current view/frame generation and matching per-tile
sample rate; IDs from different rates cannot be interchanged. No claimed
runtime speedup, temporal flicker elimination or silhouette/STRATA parity.
Stage 15B whole-view path remains the available live-source baseline.
