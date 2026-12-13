# TerraWeave Geometry Clipmap × MACRO — stage 6c3b

Integration branch: integration/terraweave-macro-20261130.
Previous HEAD: 87a862dacbde3df71fad0c584aa91060ecdc4dd7 (6c3a).
Both original source branches and main remain untouched.

## Source commits

- 08ae65d3d03c1b3db094b89907d6a6629340a2b3, 6205f74d7d7d81c534b60d01f30fa91fbc3021cd, 248973c319f383866403e569d28e1e51192cb391 — exact logical periodic RG16 derivative bounds at asset upload; validated bytes, outward rounding and no new resource owner.
- 2c8cc05d97410291daa728c680e88078614e60f5, 3d07c342704faf658fda6727ea81c08c3fb36154 — optional existing-owner normalized linear height certification, actual texture extent and combined-field bounds packed into the existing U6.
- 3e1343c0fcd15706b126d433268a22de602764bd, c5b18f80163db0ad6c3772e7ed66097bdca1d047, be9c2113ab3376b28ddd7f90ed4632f4f2966a29 — combined detiled/scaled/mixed height shaders, strict slope certificate and bounded bracket.
- b64887693b3657fef37fbf1b07bd7b94f149a46f — integration into all four existing native/replay source phases.
- ee37c5506d4fd583b2f7c417f883a6912461242c — reusable MacroCombinedReliefRay.h C++ oracle.
- 176f88bebfb4bf8f4bb8295514cbb6381d879f0f — native ray, derivative, shader-source and recorded U6 tests.

## Architecture / ABI / route

No averaged independent depth hits. Build one combined signed height
field from the existing stable per-slot phase table, original logical
periodic RG16 charts, canonical terrainVirtualTap hash/quarter turns
and four smoothstep detile weights. Apply authored half-octave UV scale
and footprint fade; clamp per-tap relief to the authored bound. Mixed
slots use the actual terrainControlHeightBlend from the existing PBR
path, not a second material blend. Retain the original explicit UV
gradients for the final material sample at the combined hit.

The asset-time upload now derives conservative absolute partial
derivative bounds in metres/UV from quantized adjacent codes, including
the last/first logical texel boundary on each axis. Include roundoff
headroom and round outward. Never treat array padding as the logical
chart. Store slopeUv on the immutable existing relief publication.
No additional texture, GPU resource owner, mesh, point cloud, per-draw
height scan or upload. Existing U6 remains 32 x 112 bytes: for relief
slots grain.yz are the certified slope bounds, shape.w is the optional
normalized PBR height extent; zero slope certificate is unsupported
for the combined route. Original grain-only and single-chart ABIs
and all 64 pipeline keys remain intact.

For nonzero material height contrast the host must set
TerrainControlPbrAssets::macroHeightBlendLinearCertified only after
certifying normalized, repeat, translation-invariant linear/trilinear
height sampling at fixed gradients. Actual Device metadata must be
R8 or RGBA8 and at most 16384 per axis. The normalized height
derivative bound includes detile weights and maximum texture extent;
the logistic blend slope uses 0.174 * strength (outward-rounded
ln(2)/4). VT nonzero height contrast is currently excluded because
page transitions do not yet have a continuity certificate. VT with
zero contrast, pure detile and scaled single height charts are
admitted by the same combined field. Both active mixed slots must
have published continuous relief. Missing certificates keep ordinary
PBR; the existing single-chart relief and grain-only routes are
unchanged.

## Intersection and rendering

The mixed/detiled field is not a single bilinear chart; do not apply
the original per-cell quadratic root formula to it. Combined relief
is world-Y elevation over the local selected terrain plane. Ray rise
is dot(toward,normal)/normal.y, with near control, normal.y>0.99,
frontward ray dot >=0.6, finite precision, detailed-chart and
categorical-boundary envelope checks. Derive a conservative spatial
slope L including per-slot periodic gradients, detile weight
derivatives and height-contrast blend. Admit only if
rise > 1.1 * L * length(toward.xz). This guarantees strict decreasing
residual in real arithmetic on the certified field. No arbitrary
grazing/nonmonotone or multi-root ray claim; GPU precision/hardware
sampling still require acceptance.

F(t)=H(position.xz+t*toward.xz)-rise*t. For an admitted positive
start, bracket the unique positive root within the amplitude/camera
bound and refine with at most 18 bisection iterations. Keep the
farther bracket endpoint, never a partial or unbracketed near hit.
Negative/zero field, invalid or exhausted bracket, unsupported slope,
precision, material or projected depth fall back. Base phase never
changes depth. Main/native-centre/candidate use the same actual field,
original projection and selected geometry. Candidate metadata only
publishes a complete actual hit. Continuous mapped normals are
preserved; no second application of normal-derived slope.
The earlier exact bilinear single-chart solver is retained for
non-detiled neutral-scale unmixed charts.

Host/importer still needs to provide the certified immutable relief
assets. The armed optional HDR route, exact U6/texture/fence capture,
selected command replay, budget and unsupported scene/pass blockers
remain unchanged. No default scratch host, no arbitrary receiver,
large-world/submicron, composite grain or displaced-base residual
parity claim. This stage implements a useful bounded combined route,
not all possible combined terrain intersections.

## Verification

Executed:
- 32 relief shader source permutations (regular/seam, direct/VT,
  near/far, main/native/base/candidate) from fetched literal sources
  and translated actual C++ splice bodies. Exact anchors, unique
  canonical tap helper and texture binding, source order, unchanged
  vertex, phase-only trace/depth and fixed gradient path verified.
- Independent deterministic double-precision field oracle:
  32,000 Lipschitz/amplitude pairs, 4,000 detile seam comparisons,
  10,000 rays with rotated/scaled charts and actual logistic blend.
  9,812 admitted, 188 safely refused; 4,937 positive hits and 4,875
  misses in admitted cases. Max lower-bracket error 8.29e-8 m in
  that fixture, not a GPU or general accuracy bound.
- Exact standalone MacroCombinedReliefRay.h (3093 bytes,
  FNV-1a 4097872312, checked against repository source) compiled
  clang++ C++20 with -Wall -Wextra -Werror -O2 and executed.
  100,000 deterministic clamped-linear ray scenarios PASS
  (49,931 hits, 50,069 misses); analytic bracket and unsupported,
  clipped-ray and invalid-sample refusal tested.

Added regression code to existing geometry_clipmap_gpu_contract:
periodic encoded derivative bounds, altered-byte refusal, combined
ray oracle, all 32 shader source paths, actual slope and normalized
height extent U6 binding through retained relief publication.
Repository C++/CTest NOT RUN. The mock-RHI fixture is not GPU hit proof.
No glslangValidator found; git ls-remote in current container failed
DNS (Could not resolve host: github.com). Native GLSL/MSL compilation,
Metal/Vulkan real raster, visual and performance acceptance, catalog
and feature gates NOT RUN.

Mac commands (not executed here):

```bash
git fetch origin
git switch integration/terraweave-macro-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -DAIVERSE_BUILD_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-macro --target aiverse_geometry_clipmap_gpu_test aiverse_macro_gpu_screen_tests -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-macro -R '^(geometry_clipmap_gpu_contract|macro_gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: 6c4

Composite height + grains and displaced-base residual relief.
Extend the combined route with bounded nearest-root search for
nonmonotone fields and actual VT height continuity certification;
never publish unresolved or averaged depths. Expand slope/metric
coverage and keep the canonical material controls. Large-world/
submicron precision, grain-local colour, automatic host/importer,
scratch lifetime, pass parity, Studio/MCP and real GPU QA remain open.
Do not merge main.
