# MACRO Stage 08B — procedural colour in the existing PBR shader

Branch: `feature/macro-microgeometry-20261130`.
Stage 08A base: `4d1ced497af8744352b71ce99f229bfb828f7f92`.
Portable ABI: `79ec473b417f908150b079be17330714abded7f6`.
CPU hash alignment: `b812b2d990e5716cd4b7879560c2aa8f1d0f4c6c`.
GLSL/MSL shader field: `90050730fa3c9d9d95bee639df8be83c0b47fc6e`.
GPU material batching: `52e1a7338bd382fc4f0d0469087edbc1752070b6`.
Renderer shader key and submission: `e16f4cd662bbc69e09195bb473dc3ab17125c421`.
Shader fixture: `038e0d41e58e880af4822c1ab7b4d0bd354c789c`.
CMake: `9e4077668bb9d0d5fe6ce5ba4a679bac2c9a6825`.
Manifest: `b080e2c88a623d086dc0d1cfbbcbe3a2a09f337c`.

## Delivered
- MacroAppearanceShared.h: portable 32-bit lattice hash/seed and 48-byte
  U6 appearance ABI. CPU coherent colour oracle uses the same hash.
- MacroAppearanceShaders.h: GLSL/MSL coherent colour field with metric UV,
  projected footprint attenuation, constant full-band normalization and
  finite-coordinate guard. Transactional source injection before tint/lighting.
- Renderer3D.h/Renderer3DModels.cpp: separate shader/pipeline permutation,
  opt-in main opaque PBR route, exact U6 binding, retry of the original
  pipeline if the optional variant is unavailable. No new mesh, geometry
  buffer, point buffer, texture authority or render pass.
- GpuMaterialState.h: active appearance parameters participate in existing
  hash/equivalence; disabled materials keep legacy grouping. GPU ICB
  admission/revalidation declines active appearance until its ABI supports it.
- tests/render/macro_appearance_shaders.cpp and CMake: source/ABI/batching
  fixture, optional GLSL ES/GL33/Vulkan compile of regular and MRT variants.

## Limitations
This is fused **material colour only** on the original LOD/STRATA raster.
It does not yet resolve meshless points, displaced depth, silhouette or
visibility. Source normal/height maps and lighting remain as before.
Float UV derivatives and a precision floor limit deep-zoom colour detail;
the existing grain-local double-precision reference remains separate.
The unreleased CPU hash was changed to match the portable shader hash;
the hash lattice repeats every 2^32 cells. GPU shader uses domain 0,
so identical material instances share a pattern. No unique unknown
real microstructure is recovered. Material morphology/pigment presets,
coupled normal/height/roughness and Shader Graph support remain pending.
Only admitted opaque main-view PBR variants use this optional colour field;
graph/VT/environment/dynamic GI/subsurface/deformation/LOD-fade and
unsupported GPU ICB paths retain the base. Shader failure retries base.

## Verification
Tests NOT RUN. No full checkout, native Metal compilation or visible GPU
acceptance in this environment. Source fixtures are not a pass claim.
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_appearance_tests aiverse_macro_appearance_shaders_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(appearance|appearance_shaders)$' --output-on-failure
python3 tools/skills/catalog.py check
```
The shader fixture compiles GLSL only when Vulkan/glslang is configured;
otherwise it checks source/ABI. MSL native acceptance remains necessary.
Next: connect renderer-owned visible surfaces to the GPU screen evaluator,
resolve meshless point coverage/depth and use canonical material/grain-local
appearance in that path; realistic material presets and visual/temporal
performance evidence. No main merge.
