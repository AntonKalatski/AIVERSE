# MACRO Stage 08A — procedural colour beyond source texture resolution

Branch: `feature/macro-microgeometry-20261130`.
Stage 07B base: `1e2c2f0f9081dd772e129378154afa21aa223d94`.
Material profile: `650dbca3732979b04f3fee7b295999a847d653cc`.
Material import: `5239128b16e4f494a429b7184aee93e68c6601f7`.
CPU oracle: `7dbafc7206b996edc577307315d4a8da2f0de43e`.
Appearance tests: `9fca6474ecdc71b495f7985818b541e00f9d9aed`.
CMake: `25b77f2be023f420fe8678876b1428e8c7dde1d8`.
Material parser fixture: `160b1122da99db1d1de519539b6c92a386073c5d`.
Feature manifest: `a3f8efe6824de490aa9949ec10ac857a77baea98`.

## Owner decision
Magnified source BaseColor alone is insufficient. Preserve the existing
unlit linear material as low-frequency appearance; synthesize additional
authored, material-dependent coherent bands in metric chart/grain space.
No shaded-frame colour as albedo, no screen-pixel random seed, no extra mesh.
A procedural model can invent plausible detail but cannot recover the
unknown true microstructure from low-resolution textures alone.

## Implemented
- MacroMaterialBlock.h: optional AppearanceProfile (strength, chroma,
  first/minimum physical scale, persistence, up to 24 octaves).
  Strength defaults to zero to preserve unmodified materials.
- MacroMaterial.h: validated version-1 glTF extras appearance parsing.
- MacroAppearance.h/.cpp: CPU oracle evaluateAppearance, deterministic
  coherent signed colour field, stable seed and domain key, double metric
  coordinates, smooth footprint attenuation, constant band normalization,
  bounded symmetric linear-albedo modulation and a precision guard.
- CMake and test source for determinism, interpolation continuity, footprint
  fading, disabled exact fallback, range, precision and statistical mean.
- Documentation, feature manifest, policy and skill updated.

## Limitations
Generic coherent 2D value noise only, not a finished library of material
morphology/pigment presets. Black/white saturation deliberately preserves
extremes. The renderer must supply unwrapped canonical coordinates and
linear albedo from the existing PBR path. No GPU/fused shader or live
Renderer3D integration yet, no material-specific graph evaluation, no
coupled normal/height/roughness detail, no exact BRDF/energy or temporal proof.
The previous GPU screen evaluator is unchanged; the visibility/resolve
stage remains pending. Do not execute this CPU oracle for millions of points.

## Verification
Tests NOT RUN. No full checkout or actual GPU hardware execution here.
Source/test commits are not a pass claim. Focused configured build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_appearance_tests aiverse_macro_material_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(appearance|material)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Next: equivalent filtered GPU material field, existing renderer visibility
and material handoff, fused point shading/analytic depth resolve,
material-specific microstructure presets and device/visual evidence.
No main merge.
