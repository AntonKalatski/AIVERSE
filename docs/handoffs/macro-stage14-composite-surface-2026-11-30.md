# MACRO Stage 14 — composite normal substrate and analytical grains

Branch: `feature/macro-microgeometry-20261130`.
Base: `8b2e60e8399aa0f99ebce3834b746d1d6a21cfd4` (Stage 13).
Implementation, tests, documentation and manifest through
`e07dfe00394c18367abd329afb4a8398389a63cb`.

## Delivered
- MacroAnalytic.h: shared anchored/standalone ellipsoid intersection;
  conservative swept candidate window, 64 candidates maximum, stable
  lattice ID and recentered ray quadratic. Retains the old small-grain
  profile gate and permits the continuous height profile for granular mode.
- MacroComposite.h: CPU positive nearest-hit union, signed centre anchor
  from the faded continuous tile, clamp grain upper radius to the remaining
  displacement bound. Incomplete substrate trace falls back to base,
  incomplete grain search to the complete substrate. Never add depth.
- MacroAnalyticShaders.h, MacroReliefShaders.h, MacroCompositeShaders.h:
  GLSL/MSL composite permutation, metric hit distance and grain identity,
  substrate completion status, anchored ray origin, full swept window,
  one selected depth. Only grain winners apply local pigment and rotate
  the mapped normal; substrate winners use the existing normal map once.
- MacroNormalBake.h / ModelGltf.cpp / MacroReliefGpu.h: granular mode uses
  the existing signed RG16 normal-derived chart and resident provenance.
  packCompositeReliefGpu uses the existing 112-byte U6, shape.w = total
  displacement metres; no new GPU owner or authored asset field.
- Renderer3D.h / Renderer3DModels.cpp: PBR mode 4 when both resources and
  grain profile are admitted, tex13 only when free. Height-only for
  granular Macro2 or unsupported ellipsoid profiles; grain-only if the
  derived texture is unavailable. Shader failure uses appearance/base.
- tests/render/macro_scene.cpp, macro_material.cpp, macro_analytic.cpp:
  CPU union with positive/negative/capped substrate, stable grain ID,
  oblique hits beyond 3x3, bounded fallback, auto import, GPU params,
  material grouping, source injection and optional GLSL compiler fixtures.
- Roadmap, existing skill, docs and feature manifest updated.

Key commits:
- `7f4ff3664c82bc036ac3e70cb045199969063ddd`, `7ad3893c24a5a6af5d7fddca24896cd3f68af25d`: roadmap and manifest before implementation.
- `ff1db842d638112f657df7e7c5bbb0dffa04f2c1`, `dde18f9a427fb0f5df8c698f3f8fc05c1148f40e`: shared CPU grain kernel and composite reference.
- `596f41dd5022bafb6f04b1856ad142b7f4e341be`, `2468152af26c98ee53a029bbf548706249ed7d61`, `7c39a1b8a6d219c0d02ce690204069cb05569fac`: shared shader kernels and injection.
- `7db9343047709639c8c7e0e987b25c2802874c0c`, `1a2cfa91c5041c87b7eba538ff45d6f0070e08f6`, `f1c58d5f028555c3884502a74b241ee9183c52e9`: granular bake and resource/ABI routing.
- `f5bf239f8374bdfbf434bf4e4fad86a5d15c00f2`, `35c347998b01b47084bed4344bd0b17087d08f75`: Renderer3D mode.
- `f807bedc636af0e901a4dc790a68115074843d76`, `af6061e053ce7cdcbc0b5442ab1b644c69f950af`, `15cf7bdb45d3a8b5ae41a085ab3acb1fedeecc50`, `0d6e2e60be35ffdbae1f0bb739e7b0a7ea9d9873`: numerical stability and orthographic units.
- `9ea4f8d9cf0673f49a0d920f009dc591a2598010`, `e0720cc4874e9015e4b2c9a9cbce1c77fd385529`, `944bdddfe99112a37e89bbba5e3f6e0015701320`: fixtures.
- `a70321615b96e2e0dfe0b50e838421fdbe2044c0`, `25aab454d4e3682e3e6ac27bc7768b1ea10052fb`, `e07dfe00394c18367abd329afb4a8398389a63cb`: documentation, skill, manifest.

## Actual verification
- At 944bdddfe99112a37e89bbba5e3f6e0015701320: source-only JS
  reconstruction of embedded model shader strings and replacement
  anchors: both height and composite variants 37/37 unique replacements,
  including all 11 new anchors for the composite variant. Verified the
  correct trace call and grain-only normal rotation. This is not a
  preprocessed full shader or GPU compilation.
- At 0d6e2e60be35ffdbae1f0bb739e7b0a7ea9d9873: exact
  compositeGrainWindow excerpt copied into a temporary standalone C++
  harness (1150 bytes, FNV-1a 2925989522 matched repository snippet).
  clang++ -std=c++20 -Wall -Wextra -Werror -O2 compiled it.
  PASS: 200000 deterministic windows (109493 admitted, 90507 rejected)
  and 3503776 swept candidate containment samples. Rejected windows
  preserved output and admitted windows stayed within 64 candidates.
  Also checked invalid fractional coordinates and infinite displacement.
  This covers the window algorithm, not full CPU or GPU union parity.
- Full checkout unavailable: git ls-remote failed DNS for github.com.
  Full repository C++/CTest, integrated GLSL/MSL compile, Metal/Vulkan
  native draw, catalog check, feature audit, visual captures, CI,
  performance and merged-tree Mac quick gate NOT RUN. No main merge.

Suggested focused verification in the existing compatible BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_scene_tests aiverse_macro_material_tests aiverse_macro_analytic_tests aiverse_macro_appearance_shaders_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(scene|material|analytic|appearance_shaders)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Limitations and next
Anchored ellipsoid axes remain aligned to the base chart, not tilted by
local substrate slope. Existing grain diameter/height admission, normal
bake formats/sizes, metric chart, view angle and positive-depth
restrictions remain. Per-fragment bounded loops can be expensive;
no measured GPU budget or integrated shader validation yet. Candidate
budget exhaustion conservatively retains substrate, with no claimed
temporal smoothing of that fallback. Continuous and grain footprints
are view filtered; float precision and CPU/GPU quantization parity
remain unverified. No silhouette/auxiliary-pass/STRATA parity,
signed recession or dynamic rebake. Stage 15: integrate actual
screen-sample coverage and depth resolve into the existing visibility
pipeline, preserving the bounded composite hit identity and avoiding
persistent point storage. Then material morphology, native verification
and Studio/MCP. Do not mark the feature ready or publish synthetic captures.
