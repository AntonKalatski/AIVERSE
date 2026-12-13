# MACRO Stage 13 — normal-derived height baking

Branch: `feature/macro-microgeometry-20261130`.
Base: `d39fcd05fd43d72651f92eb6098314936932812c` (Stage 12).
Implementation, tests, documentation and manifest through
`383e68975f9d5198f8911596f96f6be502cc00b1`. Concurrent work on the same
branch was reconciled in place; no force push and no second implementation.

## Delivered
- MacroNormalBake.h: prepareNormalReliefImage reuses the existing periodic
  normal-to-height solver on an unpublished CPU Model. Signed RG16 in
  linear RGBA8 represents exact zero (32768) and both signed displacement
  bounds. Deduplicate identical source generation and metric parameters
  within a Model; max 32 derived charts, 1,048,576 total texels, each
  dimension 2..512. No per-frame CPU solve or GPU readback.
- Model.h / Model.cpp: separate runtime-only macroDerivedHeightTex,
  model-owned derived image, weak immutable normal pixel generation
  identity; copy actual resident identity during texture-cache upload,
  borrowing and promotion. Source/metric changes disable stale derived
  charts. Optional height allocation failure does not reject the base
  Model. Derived charts are excluded from normal material/graph lookup,
  ordinary image name lookup and reduced VT fallback.
- ModelGltf.cpp / CMakeLists.txt: automatic opt-in normal-only bake before
  texture upload for admitted periodic UV0 uncompressed normal sources;
  reuse aiverse_macro solver library, no new geometry owner.
- MacroAnalytic.h / MacroReliefGpu.h / MacroReliefShaders.h:
  use the existing 112-byte U6 and tex13 for authored or normal-derived
  height. grain.x selects authored R8 vs signed RG16 decoding; integer
  texel reads precede bilinear ray intersection. Existing authored normal
  shading remains single application. Runtime validates resident extent,
  format, provenance and available slot; unsupported draws keep base.
- GpuMaterialState.h / Renderer3DModels.cpp: include derived relief mode
  and resource identity in batching, preserve ordinary non-baked route
  and exclude unsupported ICB permutation.
- ModelVirtualTextureFallback.h: internal height charts protected from VT
  reduction. Tests in macro_material.cpp and macro_analytic.cpp cover
  bake reuse, generation expiry and mismatch, source change, image
  isolation, encoding, budget, import, U6, batching and shader source.
- docs/macro.md, roadmap, existing aiverse-macro skill and manifest updated.

Key code/test commits:
`c58412bb0b75be10471bd396bf9fd8360c1d65eb`,
`6aabdf5eb1e6d60e9174fe6f684dfa618708f59b`,
`a956d85ecdfd5919068e65691d99a4dc68bcc116`,
`7c69f9d0c67f25fc05a3962dd686a565f67704a9`,
`4a29390104d4705f16ac1ac3556af99bf1100525`,
`7ca745e5db1158fd59b084be1436fe29d2c25b39`,
`f79abfd1da5d80fa4eb38c28988bebc45367a143`.

## Actual evidence and limitations
The exact GLSL height helper at 7ca745e5db1158fd59b084be1436fe29d2c25b39
was reconstructed locally from the prior helper and its source changes;
6774 bytes, FNV-1a 509265480 matched GitHub source. An isolated EGL Mesa
25.0.7 llvmpipe fragment harness compiled and linked GLSL 330 core and
GLSL ES 300 and drew/read back a 1x1 output. Both profiles passed all
8 cases: derived exact zero, positive bound, negative bound, half
height, unresolved footprint, authored positive, authored negative,
derived one-LSB positive. Total 16/16 isolated checks. Depth and hit
position were checked via RGBA8 output (quantized tolerance), not the
engine depth attachment. This is software shader-kernel evidence, not
real Metal/Vulkan execution, full PBR shader, scene capture or CTest.

Additional independent isolated checks at f79abfd1da5d80fa4eb38c28988bebc45367a143:
- Exact C++ codec helpers (FNV-1a 1489644674) and weak generation helper
  (79464108) compiled using clang++ -std=c++20 -Wall -Wextra -Werror -O2.
  PASS: 458745 RG16 round trips and float shader-equivalent decode cases,
  across 65535 codes and seven displacement bounds (1e-12 to 10 metres).
  Weak generation identity survived CPU eviction and rejected replacement.
- Exact macroHeightTexel GLSL snippet (FNV-1a 3236683621) compiled, linked
  and rendered in EGL surfaceless Mesa llvmpipe GL330 and GLES300. Each
  profile passed 8 exact derived codes and 8 authored red codes within
  one re-encoded RG16 LSB, including negative periodic coordinates.
  The initial strict authored assertion differed by one code from float
  rounding; the test tolerance was corrected, not the shader.
These are temporary isolated harnesses, not full engine tests.

Full checkout unavailable (github.com DNS failed in local container).
Native build, repository CTest, actual Metal/Vulkan draw, catalog
generate/check, performance, CI and merged-tree Mac quick gate NOT RUN.
No new release, no main merge. Source-only fixtures are not PASS evidence
for the feature manifest.

Focused verification for existing compatible BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_material_tests aiverse_macro_analytic_tests aiverse_macro_scene_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(material|analytic|scene)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next
Stage 14: compose normal-derived substrate and analytical grain relief
under a single displacement bound. Keep stable grain IDs and source
normal shading, use a single nearest-hit selection, no additive double
depth or duplicate texture ownership. Define conservative fallback for
unsupported combinations before enabling granular automatic bake.

Remaining: live rebake after in-place GPU/Texture Graph edits (current
identity only guards changed immutable source generations), cross-model
derived cache reuse, additional normal formats/large tiles, multiple
screen samples/tiled resolve, STRATA and auxiliary pass parity,
Studio/MCP, material morphology/presets, device visual/performance
verification. A normal texture alone does not determine unique physical
height; bake is a bounded periodic least-squares approximation.
