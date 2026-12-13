# MACRO Stage 15C3c2 — opt-in renderer-owned local PBR replay

Branch: `feature/macro-microgeometry-20261130`.
Base: `0315034efaaa2f1c16b7661988d9713090007dd3`.
No merge to main.

## Delivered
- `MacroTileModelShaders.h`: transactional GLSL/MSL injection after existing
  mode 0/1/2/3/4 shading. Independent native-centre, base and candidate
  outputs; U7 / Metal buffer 8 stores clip crop, original physical screen
  site and exact 16-bit owner halves. Full view matrix remains unchanged
  for PBR/analytic ray projection; crop xy only. Native depth metadata
  follows the recorded original mode; base has no analytical depth;
  candidate state is ready only on a complete analytical hit. Ordinary
  occluders still write depth. Shader cache keys include replay phase.
- `Renderer3D`: binder consumes original source slot, actual selected
  geometry ranges and original MACRO mode. Existing PBR binding with
  checked pipeline; no fallback to another shader/range during replay.
  Opt-in `enableMacroLocalTiles` or `AIVERSE_MACRO_LOCAL_TILES=1`
  with active PRISMA and valid device lease. Current automatic path
  requires compatible rigid built-in model-only opaque geometry.
- RHI: homogeneous single-sample RGBA32F attachments on Metal/Vulkan,
  Vulkan narrowly validated RGBA16F render+storage target; new
  setPipelineChecked and drawIndexedChecked for strict replay encoding.
  No generic default-path change to legacy void indexed draws.
- `MacroTileScratchPool.h`: eight fence-owned slots, each with seven
  scratch textures and two record buffers, same-format FP32 MRT;
  existing scene remains FP16. No same-submission scratch reuse.
  Per-slot exact dimensions, no CPU wait during rendering, partial
  allocation failures retained through real fence. Resource accounting
  integrated with existing renderer and confirmed idle shutdown.
  Max logical scratch allocation approximately 19.03 MiB at 8 full
  32x32 rate-4 tiles (assuming 4-byte depth; excludes driver overhead).
- Added per-view local tile stats, source permutation compile fixture,
  scratch/checked encoding recording fixture, docs and skill.

## Source commits
- `40714a737852f05059be59a2512a7014d2281e95`, `1b01177f1607411bc6000ecd00bd4bc51b439d62`,
  `251b7e35853ecb4deab1ec273e75b30ce36617f7`, `a8e80a74f482013e96adaead5d73005911fec93f`,
  `bba314355cd7e0f4b2c716ac166838b8e4fba093`: source injection, pipeline and binder.
- `933db74c4abe3d1af91492fe1194ee09a5cf29fd`, `a29e00efb8cc27797802c5ffccbeeb031dc8c12b`,
  `ca3e0a0ae8c354c47ac3acecd8bc7e26e872b7da`, `1cb90830dc5a13157cb3952d00d5d62f74ca4d24`,
  `cfbf8d9cc8178c4cdb92df5662077362d9d1b0da`, `2c03e905dcf1e7d1adcc9e229183546db7db9888`,
  `a2b2ee82021efb90b1600d2bf591c38932d38345`: native RHI formats and checked encoding.
- `21d7f7d4bf20acbe8da2128b67d22b57a809e8b3`, `0fea3fc9b47c8a94853cf562befffa389f624bfa`,
  `8388413aeab2140e64eb3f173593f7ef159ec3e4`, `55c1c076817a4823f50b73ab66dbe18b65f94222`,
  `6e8db1ed684b71bfd3a9c2c51a508bdd5bec985d`, `cb125cf32c5d599d981ec496cd78e8044342ca5c`:
  strict replay, pool, renderer registration.
- `9845ed915196909f33e02e039e2dc6adfce07ca4`, `98506620cb16f176a18a09d17e2fedaa92d38093`:
  repository fixtures (not run).

## Actual verification
Copied exact repository headers and verified FNV-1a:
- MacroTileModelShaders.h: 6557 bytes, 265220553.
- MacroTileScratchPool.h: 5871 bytes, 3101490445.

Executed in the isolated Linux container:
```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c3c2/check.cpp -o /tmp/macro15c3c2/check
/tmp/macro15c3c2/check
python /tmp/macro15c3c2/raster.py
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c3c2/pool.cpp -o /tmp/macro15c3c2/pool
/tmp/macro15c3c2/pool
```

Shader test uses synthetic shader anchors and copied existing return
rewriter/helper functions, NOT the full engine PBR source. PASS 12
valid source-injection permutations and 3 invalid base-depth cases.
Actual Mesa llvmpipe 25.0.7-2 OpenGL 4.5: 12 generated GLSL vertex/fragment
pairs linked, 380 synthetic raster cases, 1489150 metadata/depth pixels
checked including physical screen mapping, clipped edges, 1/2/4 rates,
complete/incomplete hit state, discard, early return and FP32 owner words.
MSL source rewrite inspected but not compiled or executed on Metal.

Scratch test uses minimal recording Gfx/evaluator stub (not real RHI):
PASS 10000 acquisition attempts, 5106 accepted, 4894 refused, no premature
reuse, hard eight-slot cap, partial allocation and failed idle retention.
Full checkout/engine compilation, repository CTest, actual built-in PBR
GLSL/SPIR-V compile fixture, Metal/Vulkan execution, renderer captures,
catalog check/generate, feature audit, performance and merge gate NOT RUN.

## Remaining
- The default feature stays OFF. Compatible model-only experimental
  path is wired in source, not a proof of native completion or visible
  correctness. Actual native-centre depth equivalence needs independent
  validation against the original native depth texture.
- Ordinary mesh and custom opaque terrain, ICB, palette, deformed,
  Shader Graph, VT, GI, SSR/MRT and other incompatible combinations
  preserve native rendering. Add exact binders/ownership contracts for
  these instead of skipping their occluders. No mixed-owner edge resolve,
  silhouette expansion, per-sample depth write or temporal guarantee.
- Native PBR/shader and RHI acceptance, visual zoom/pan captures, memory
  and GPU timings, authoring/Studio and final merge remain pending.

Focused configured BUILD_VOLUME verification:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_appearance_shaders_tests aiverse_macro_gpu_screen_tests aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(appearance_shaders|gpu_screen|gpu_screen_metal)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Metal target requires AIVERSE_MACRO_GPU_TESTS=ON.
