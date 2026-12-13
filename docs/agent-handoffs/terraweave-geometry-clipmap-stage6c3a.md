# TerraWeave Geometry Clipmap × MACRO — stage 6c3a

Integration branch: integration/terraweave-macro-20261130.
Previous HEAD: 48305abb3b0716b8b2001dc44face80b6cea69d3 (6c2b).
Both original source branches and main remain untouched.

## Source commits

- f6d0da445b81461d58b0e3905c7e94fbc7c8264b, c0cd43feab0d0f6203919c9c20d722bb85743bd4 — TerrainControlMacroRelief.h: canonical signed RG16 height upload layout, asset publication and exact byte validation.
- 4dac6fc4d8ec9f0d3866e36589ace7642e43bee3 — GeometryClipmapMacroReliefShaders.h: canonical height traversal adapted to logical per-slot array extents and four native/replay phases.
- f063bdd340f84fe552bea41c50dc622d25219a8c, fe3ec1590e94b702fbc690777926b331e7e1356f — shared chart publication independent of colour strength; optional retained height array on existing material assets.
- 9128fc7be88b5505a83c7fc701fa456e059298b9 — actual Clipmap native/main/replay binding, distinct relief-capable pipeline keys, grain-only fallback.
- 234848c93d6f15e978ca2d9223caa617bb85ae0c, 3aa513d5a5c6e6b50bc3a849e7af3b33787ccb45 — source and recording-RHI regression cases.
- f1d103dba2648424a5d49af7e27c42abe9e3321f, 6c8f5311accc27666288b3b95c6437ecd11b92d8, 6592a60faa647a21dcc0daf49d77c66f4de720b5, 165c0d2d166d02591a95cb305a566ee15889423d — optional U5 fallback, continuous-vs-grain demand rate and updated source comments.

## Asset publication and ABI

TerrainControlMacroRelief.h reuses the already canonical
TerrainControlMacroPalette / NormalHeightTile and macro::encodeDerivedRelief.
buildTerrainMacroReliefUpload creates one padded layer per eligible slot,
with the original logical width/height retained in its canonical tile.
No resampling or new solver. All padding is exactly signed zero. A single
linear RGBA8 array contains signed RG16 in RG, mip 0 only, at most
32 layers, 512 texels per axis and 1,048,576 physical texels (4 MiB
logical GPU image storage). This bound includes padding. No per-frame
bake or texture allocation.

The existing terrain asset owner allocates a new array using
terrainMacroReliefTextureDesc and calls uploadTerrainMacroRelief before
publishing it on TerrainControlPbrAssets::macroRelief. Validate actual
device texture metadata, complete layout, all source heights and exact
encoded/padding bytes before the first transfer. Reject partial/edited
upload plans. Failed transfers publish no lease; the caller owns actual
fence/budget retirement of the incomplete array. Existing retain and
markUsed must also cover the relief texture lifetime. Do not upload into
a published array. Actual importer/automatic asset owner creation remains
pending. The ordinary terrain material is not rejected when this optional
publication is absent, invalid or unsupported.

Keep the canonical 3584-byte U6, 32 x 112-byte AnalyticGpuParams.
A nonzero appearance.keys[3] identifies one-based relief layer;
shape.xy is the original chart width/height and grain.x selects RG16
decoding, grain.w the physical height bound. Grain-only records retain
keys[3]==0 and the previous canonical ABI. Use macro::packHeightReliefGpu
for height slots and macro::packAnalyticGpu for grain-only slots. Baked
Granular profiles can render continuous substrate alone, not composite
grains in this stage. U5 fixed chart publication no longer depends on
procedural colour strength. When U5 is unsupported, preserve ordinary
PBR rather than suppress terrain. Macro2/3 may use continuous relief.

## Native/replay pipeline

GeometryClipmapMacroReliefShaderSource extends the four existing grain
phases by adapting canonical kHeightReliefGlsl/kHeightReliefMsl. Only
texture array access and the original logical chart extent are changed
in the canonical ray kernel. Integer texel wrapping stays inside that
chart, not the padded physical layer. Use slot 14 (15 slots total) so
direct/far/VT resource bindings remain unchanged. Actual terrain phase
table gives UV/derivatives for the current effective slot. Admit only
single near control, no detile, neutral scale, fully detailed material
chart, categorical-boundary and precision guards, n.y>0.99; the canonical
solver itself enforces locally orthogonal metric axes and toward-eye
ray constraints. Rotated UVs and shallow slopes may qualify; no claim
of arbitrary slope or nonmetric terrain support. Canonical periodic
bilinear cell traversal and quadratic nearest-positive-root solver are
reused with the original frame projection. Base keeps ordinary depth.
Main/native-centre/candidate use the same height field and ray contract.
Only complete actual hits certify candidate metadata; misses keep base
coverage. Resample PBR at the hit position with conservative footprint,
keep authored mapped normal (do not rotate it by the same height slope
again); grain-only hits retain their existing normal rotation.

prepareMacroGrains retains the exact optional relief publication alongside
the existing geometry/material/projection/fence U6 lease. Prewarm all
four phases for each possible selected direct/VT and regular/seam route.
64 distinct pipeline keys include relief-capable vs grain-only mode.
If relief metadata/texture slots/warmup fail, use the existing supported
grain-only route if available, otherwise ordinary PBR. Actual main and
scratch bind the same immutable texture handle and U6. Pipeline identity
prevents an ordinary or grain-only main draw from upgrading to relief
during replay. No new geometry, buffers, texture uploads or waits in
draw/replay. Existing fenced shutdown retires created pipelines/shaders;
the array belongs to the existing external material asset owner.
Existing macroGrainDraws and macroGrainReplayBinds count analytical-route
commands (both modes), not per-fragment hits or GPU execution.

The explicitly armed HDR tile integration remains the opt-in boundary.
Receiver/MRT/debug/scene inventory blockers are unchanged; default host
scratch registration remains pending. Shared broad near-control demand
now requests 2x2 for continuous-only publications and up to 4x4 when a
grain-only Macro3 slot exists. Actual eligibility is per fragment.
Existing budget downgrade applies. No demand/coverage claim for arbitrary
mixed, detiled, scaled, far/default or already-displaced terrain.

## Verification

Executed independent JavaScript source/algorithm checks using fetched
literal shader sources and actual string splice bodies:
- 32 relief source permutations (regular/seam, direct/VT, near/far,
  main/native/base/candidate), exact anchor cardinality, unchanged vertex,
  unique slot 14, logical layer extent, MSL declaration order and phase
  metadata/depth contract.
- 64 unique pipeline keys across relief/grain-only route variants.
- 197,757 logical periodic wrap comparisons for sizes 2..512.
- 100,005 signed RG16 encoding/decoding error-bound cases.

Extended existing geometry_clipmap_gpu_contract native source for
heterogeneous tile packing, exact padding, altered bytes, duplicate
layers, canonical U6, cap/absence refusal, zero procedural colour,
optional uniform fallback, continuous/grain demand rates, all 32 source
variants, actual relief texture slot binding, distinct pipeline identity,
prewarm refusal, unchanged selected draw ranges, no draw-time uploads.
C++/CTest tests NOT RUN. The recording fixture uses mixed/detiled
control to verify binding, not certify a real relief fragment hit.

Current container: git ls-remote returned Could not resolve host:
github.com. Clang exists but no repository checkout or native build;
no glslangValidator found. Writes/reads via authenticated repository
connector. Native compilation, catalog/feature gates, MSL/GLSL compile,
Metal/Vulkan real raster acceptance, visual output and performance
NOT RUN. No main merge.

Suggested Mac commands (not executed here):

```bash
git fetch origin
git switch integration/terraweave-macro-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -DAIVERSE_BUILD_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-macro --target aiverse_geometry_clipmap_gpu_test aiverse_macro_gpu_screen_tests -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -R '^(geometry_clipmap_gpu_contract|macro_gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: 6c3b

Actual mixed/detiled and non-neutral-scale height field evaluation
using the existing terrain material height blend and stable control
transforms. The blend/detile field is not a single bilinear chart:
do not silently reuse the single-chart quadratic solver or average
independent depth hits. Implement a bounded complete intersection
contract on the actual combined field, then canonical height+grain
composite and residual relief for displaced Clipmap bases. Add tighter
material-aware demand, importer/asset publication and host scratch
ownership. Large-world/submicron precision, grain-local pigment,
shadow/GI/SSR/temporal parity, Studio/MCP and native acceptance remain
open.
