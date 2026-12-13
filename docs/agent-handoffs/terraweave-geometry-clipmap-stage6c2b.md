# TerraWeave Geometry Clipmap × MACRO — stage 6c2b

Integration branch: integration/terraweave-macro-20261130
Previous HEAD: faf06828aee0a975318cd20c7ebb760c1953647f (6c2a).
The original source branches and main are unchanged.

## Source commits

- e961ea22b5a9925e55095b997de6c6701e43ecfd, efd34d82fb98564990203a3eb46c182e766aa590 — GeometryClipmapGpuRenderer: immutable frame grain lease, all-phase preflight, exact actual main/replay binding and resource retirement.
- 733cff8659d9b2ecd285468487a074df2f590f79 — Renderer3D: native custom depth admission and shared bounded demand API.
- 2eaa07641fa8af0cdd2b3e3c164e1e4052806178, 5548905ea5915774255a30bc09e4b4147d7d013f — GeometryClipmapMacroReplay: exact captured camera/U6 and actual selected grain mode; precomputed demand bounds.
- 0ffc420471fa2b40b9eebb7357ef09a91f099532, 8aec266ff97a214ee0a36f6659116314e3aa9694 — recording-RHI regression source for native and replay pipeline identity, U6, rejection and retirement.

## Native API / architecture

GeometryClipmapGpuRenderer::prepareMacroGrains returns an immutable
GeometryClipmapMacroGrainLease for the exact owning renderer, geometry and
material lease, finite current projection and submission fence. It packs
the canonical grain-only U6 (3584 bytes) from the authored palette and actual
camera direction/projection type/depth convention. Requires HDR RGBA16F,
Metal/Vulkan, the existing U5 appearance publication, no displaced base,
compatible palette and uniform capability, and all four warmed phases.
Direct and possible VT routes, regular and seam, have distinct pipeline
keys (32 total); NativeCentre uses RGBA32F; Base/Candidate use scene-linear
RGBA16F + RGBA32F MRT. Main uses ordinary scene-linear RGBA16F target.
A pending/failed pipeline or source splice refusal preserves the ordinary
route. No shader creation, new geometry, texture uploads or waits in draws.

draw/drawMasked accept an optional final grain lease argument. They select
the actual direct/VT route first, then use grain only when the entire
main/native/base/candidate set is ready and the lease matches the current
view, material, projection and submission. A masked draw and its seam
are admitted together. GeometryClipmapReplayDraw retains actual pipeline,
grains flag, range and original U0. BindMacroReplay uses that flag, verifies
the main pipeline identity and matching U6 publication, chooses the actual
phase pipeline and rebinds original U1 and all original resources.
It never upgrades an ordinary main draw to an analytic replay. Missing or
stale grain lease refuses an analytic draw rather than silently changing
provenance. Existing replay helper owns the actual indexed scratch calls.
Counters macroGrainDraws and macroGrainReplayBinds record encoded operations,
not actual GPU completion. All pipeline/shader resources use existing fenced
shutdown; the grain lease pins geometry/material until release.

registerGeometryClipmapMacroReplay now attempts grain preparation only in
the already explicitly armed HDR tile integration path. Unarmed ordinary
diagnostic terrain remains unchanged. At the actual main callback require
the current selected ledger, no known blocker, matching camera and HDR,
no debug route, no material/surface receiver or surface MRT request.
A failed guard keeps the existing 6c1 ordinary replay. A blocker discovered
later still suppresses scratch composition; previously encoded native
grain depth is not retroactively undone. This is a limited optional native
experiment, not a claim of full scene parity or default host activation.
The existing scratch owner/callback still must be registered by the host.

Before encoding, prepare one conservative near-control XZ bound, using
masked block and seam height bounds if available and full signed
centimetre source range for unmasked terrain. Only after actual recorded
grain draws and complete capture submit one demand at priority 2 and
4x4 requested samples to Renderer3D's existing collector. Existing
sample/job/visit budgets and 4x-to-2x downgrade apply. This is broad
material-region demand, not exact visible coverage; may include ordinary
or unresolved fragments. No per-fragment CPU visibility test, second
camera, point cloud, recull, or scene depth writes by the tile composer.
Actual eligibility and hits remain in the canonical shader.

## Verification

Executed independent JavaScript source/algorithm checks on the fetched
repository contents:
- 32 unique pipeline indices derived from the actual grainKey expression.
- 128 independent readiness combinations over all eight routes.
- 180 near atlas boundary/rebase comparisons.
- Source guards for exact U0 member, original lease/projection/fence,
  actual pipeline/phase, U6 bind sites, receiver/MRT fallback and demand
  after encoded grain draws.

Initial editing script refused an ambiguous fence anchor before any
write; narrowed edits to the individual draw functions. Review caught
the incorrect U0 member spelling in the first source commit; fixed
to viewProjection in efd34d82 before completing the stage.

Extended geometry_clipmap_gpu_contract recording source for pending warmup,
small U6 capability, baked-substrate refusal, masked regular/seam native
draw, exact immutable U6/U0 and ranges, distinct three scratch pipeline
identities, missing/stale lease, projection mismatch and no new buffer
or height uploads, fenced pipeline retirement. These tests are NOT RUN.
The mixed/detiled fixture tests the RHI binding route, not actual analytic
fragment hits. No native compiler/GPU execution or visual parity claim.

Current container: git ls-remote failed "Could not resolve host: github.com".
Writes and reads use the authenticated GitHub connector. Native C++/CTest,
catalog/feature gates, MSL/GLSL compilation, real Metal/Vulkan and timing
remain NOT RUN.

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

## Next: stage 6c3

Extend beyond grain-only flat near single charts: canonical baked normal/
height substrate, continuous mixed/detiled relief, correct height and
grain composite ray with actual direct/VT material taps, and residual
frequency contract for already displaced terrain. Remove appearance-only
dependency from geometric admission without changing canonical chart
identity. Improve demand selectivity and host scratch ownership/registration.
Grain-local pigment, large-world precision, shadows/GI/SSR/temporal,
Studio/MCP and actual native and performance acceptance remain open.
Do not merge main.
