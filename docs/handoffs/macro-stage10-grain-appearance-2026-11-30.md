# MACRO Stage 10 — grain-local procedural pigment

Branch: `feature/macro-microgeometry-20261130`.
Stage 09 base: `eb98b261629c720ef78a0c47cd109dbc561ec21b`.
Material profile: `2fef40e7516ab51bdfaeaa2a42df8b954e0d4361`.
Import: `3b0595308bdfcf0f5f2d0edb1bb83b63c715d283`.
Grain domain: `d446b94f27e7babb9a22de8254283f85337eafd3`.
Analytic hit and ABI: `8ef0b5d763e489c74fecbc3796ff2b227bdaa4b3`.
Batching: `b4f1fb358db7fcf1ba3be033b70ad9f861524131`.
CPU appearance oracle: `2a0eb8eea6cb0eed92793bd2f8bab4bd9d207251`.
GLSL/MSL appearance: `1b93d33966bcb9b5ce86e4bae587cc2604df189a`.
Test sources: `576de1f200bb1f571c6247ef665d74218d046c00`,
`a731b6a11f757aa71d60ddabebc4bcdbbf1bee9f`,
`a48a1d28ac21a87b142b23258d6f9fa9c56b0d2b`.
Manifest: `d80d598ad6cf16bbee7049e9da51ec293ab1efe1`.

## Delivered
- AppearanceProfile adds grainMix and grainTint, validated and imported
  from version-1 material extras. Defaults 0.65 and 0.5; strength is
  still zero by default, so unmodified materials remain unchanged.
- AnalyticHit carries stable cell ID, local metric coordinates and a
  footprint widened near glancing grain normals. AnalyticGpuParams
  extends U6 to 112B, preserving the 48B appearance-only prefix.
- evaluateGrainAppearance CPU oracle and macroGrainAlbedo GLSL/MSL
  evaluate deterministic grain-specific pigment plus coherent local
  bands. Blend towards the original chart field on projected size fade
  or a miss. Existing PBR albedo is the base reference; no screenshot
  colour, screen-space random seed or new point/mesh buffers.
- Material-state hash/equality and existing CPU/import/analytic shader
  source fixtures cover the new controls and ABI.

## Verification and limitations
No executable tests run; the current environment has no full checkout,
github.com DNS resolution, native Metal or visible GPU test capability.
No compile, GPU parity, visual, performance or acceptance claim.
The colour field is generic 2D synthetic appearance; true material
morphology/presets, physically measured pigment and coupled normal/
roughness detail remain pending. Local coordinates improve numerical
range after a hit but cannot restore precision lost in float source UV.
The actual renderer still evaluates one analytical hit per covered
source fragment; separate tiled compute visibility/resolve and multiple
sample coverage/depth integration are not wired. No silhouette/auxiliary
pass or verified STRATA parity. No main merge.

For the configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_appearance_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_appearance_shaders_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(appearance|appearance_shaders|analytic|material)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Next: normal-driven continuous relief and true screen-sample coverage/
depth resolve, realistic material-specific microstructure and native
GPU/visual verification. Keep original mesh/STRATA ownership.
