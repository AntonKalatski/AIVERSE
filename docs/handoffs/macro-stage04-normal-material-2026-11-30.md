# MACRO Stage 04 — normal-first material reference

Branch: `feature/macro-microgeometry-20261130`.
Stage 03 base: `44b0cb1a306965704e21d7e64dd9fdefadfe4114`.
Normal reconstruction source: `b075e38cd78d7532c7fe7e5db20ec18667c61a32`.
Material import: `efebe1428fb4a28ae33f8cb9e671d72379e39b70`.
CMake: `432ac00f6b91da8349264c142f60cdd1ff2f9118`.
Latest CPU grain/material adapter: `ad659a33509ab9945bb005fb44ed6e74942b1ae9`.
Test sources: `b081a5b5c1119260aa10bd206f019a7e6e067dcc`.
Manifest/doc state: `89189f035a6f1bba6770203eb6512eacc9d45198`.

Owner requested normal-map-driven MACRO and invited an alternative. The chosen
architecture makes normal maps primary, with optional explicit height and a
granular procedural mode. Normal maps alone cannot uniquely determine geometry.

Implemented:
- MacroMaterialBlock.h: opt-in MaterialProfile (normal, normalHeight, granular),
  physical metric scale and displacement bound, stable grain profile, tier cap.
- MacroNormal.h/.cpp: bounded periodic tangent-normal slope integration using
  conjugate gradients; explicit height path, repeat bilinear samples, transactional
  failure. Decoded RGBA8/BC5 XY, 2..512 texels per axis, no GPU readback.
- Model.h / ModelGltf.cpp: canonical Material::macro and versioned extras import;
  invalid metadata/missing required textures preserve the ordinary material.
- MacroMaterial.h: resolve existing normal image/pins, prepare reference relief,
  apply tier cap, configure granular patch, sample displaced deterministic grain
  and tangent normal; no automatic bake or render path.
- Macro.h/.cpp: material/view maxDetail cap; displacement included in sphere bounds.
- ModelMerge.cpp: decline opt-in material palette and static merge until stable chart
  remapping is implemented. No new texture or simulation authority.
- CMakeLists.txt, tests/render/macro_material.cpp: CPU target and test source for
  analytic sinusoidal reconstruction, displacement cap, repeat sampling, BC5,
  malformed inputs, material parsing/import, fallback, density and tier cap.
- docs/macro.md, skill, policy, feature manifest updated.

Tests: NOT RUN. The execution environment has a C++ compiler, but
`git ls-remote https://github.com/chromealex/AIVERSE.git` failed with
"Could not resolve host: github.com". The connector can commit/read source, not
run a repository build. No Metal/Vulkan device evidence. Do not mark ready.

Focused verification on a compatible configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_tests aiverse_macro_material_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(reference|material)$' --output-on-failure
python3 tools/skills/catalog.py check
```

Limitations: no actual render pass, no automatic normal cache/cook path,
no texture mip selection for normal maps above 512, no nonperiodic solve,
no mismatched normal/height dimensions, no live material shader graph,
no physical surface chart adapter, no scene-wide budget, no Studio/MCP/export.
Existing PBR remains the rendering path; imported material data alone does not
enable explicit microgeometry. Height orientation may differ after amplitude
limiting; production shading needs residual normal/coverage handling.

Next: bounded scene budgets; canonical mesh/terrain surface sampling and cached
normal relief source with per-page bounds; actual CPU/RHI visible microgeometry
then GPU compute/indirect Metal and Vulkan, mobile fallback and multiview.
No main merge.
