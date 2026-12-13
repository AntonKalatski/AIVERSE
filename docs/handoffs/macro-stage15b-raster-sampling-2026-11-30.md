# MACRO Stage 15B — bounded whole-view raster sampling baseline

Branch: `feature/macro-microgeometry-20261130`.
Base: `97f5962ce13a973417b27ca9699b60083634b01d` (Stage 15A supplemental evidence).
Code, fixtures, docs and manifest through `036b6f6b572a02c74bd02c834a24b67900849852`.
Main ancestry checked: `aa9a389d2ba9c6621df6f8abe200630080fcb143`
was the current main and merge base (branch ahead 291, behind 0 before this
stage). No main merge or publication.

## Design decision and implementation
The portable RHI does not resolve multisampled depth. Do not invent a
single-sample mixed-depth value or attempt to switch only the MACRO draw
to a different MSAA sample count. First add an explicit whole-view
integer supersampling baseline through the existing Renderer3D/PRISMA
scene owner. This is intentionally not the final local tiled producer
and does not feed Stage 15A's stamped resolve records.

- MacroRasterSampling.h: integer 4/2/1 planner, hard cap 8192 per axis and
  16,777,216 raster sites for supersampling. Preserve native output
  resolution when disabled or over budget; no partial viewport.
- Prisma.h/.cpp: native opt-in setMacroRasterSampling(rate,budget) or
  AIVERSE_MACRO_SSAA=2/4 when rate=0. Existing hosts already negotiate
  renderSizeForOutput before beginScene. Preflight scene HDR colour/depth,
  output HDR scratch colour/depth, and resolve/composite pipeline handles.
  Verify actual target extents/formats through RHI. Existing size cache and
  fence retirement remain the sole target owner. Current sequential view
  plan consumed at resolve; invalid plans preserve fallback.
- Strict compatibility: High/HDR, Metal/Vulkan/GL33, display-only effects
  allowlist, no active canonical temporal/upscale/compositor or sky/fog/
  underwater. Default unchanged. No general-scene compatibility claim.
- PrismaShadersExtra.h / buildProgram: exact integer 4/16 HDR colour reads
  and linear box average before display composite. Whole scene rasterized
  at the larger extent; ordinary geometry participates in depth tests.
  Source depth remains at that extent, no reduced mixed-depth attachment.
  PrismaStats records rate, budget limitation and encoded resolve.
- PrismaScreenLighting.cpp: suppress its existing legacy temporal blend
  for admitted raster plan, without adding any history.
- tests/render/macro_screen.cpp: planner fixtures including dimensions,
  budget downgrade, malformed requests and uint32 maximum fallback.
- docs/macro.md, docs/prisma.md, existing aiverse-macro skill, roadmap and
  feature manifest updated.

## Commits
- `965a85c022f9b0610eec4f8ed8dc512c2994ad5b`, `cd29aaf1f4ac9be3ad95bfc015f8a5cffc08f7c9`: plan and manifest.
- `1c13cc2ec8cd889fc3a5aa425597e712d7fcf5d1`: planner.
- `8bfc58e96c5cf4a1a8328ab7dc3215bfee6ace80`: native API, stats.
- `fb09053721a7c1b1fd55447f99a662f0d66b034b`, `0b763cfaa73073519c082be9db56cc6fff48b25d`: exact HDR resolve and preflight.
- `6adf89edf0b61c76952343796f7138369bd913ad`, `569486b837b4cd68875adc85d6384d34037b5742`, `50bbb019be26204ce36562416b54337293c7855c`: temporal ownership, mismatch and fallback hardening.
- `a816718ac6487be71d4a1d3e0caa212b56419f82`: planner fixtures.
- `080b3973d04c81b5cb2f76fd20906e430a9556e3`, `3ae70ca827867cee6b5cbb2f2f3a11160dfe6526`, `6531ddc0cda8e4e2a49b577a1038402f7fd5b4b2`, `036b6f6b572a02c74bd02c834a24b67900849852`: documentation, skill, manifest.

## Actual verification
At `a816718ac6487be71d4a1d3e0caa212b56419f82` copied the exact planner
header (1894 bytes, FNV-1a 1425580800) and box body (307 bytes,
FNV-1a 1676503449) into isolated local harnesses. Both hashes matched
the GitHub content.

- clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15b/check.cpp
  -o /tmp/macro15b/check; /tmp/macro15b/check.
  PASS 200000 deterministic plan cases: 192611 native, 6477 rate 2,
  912 rate 4. Independent admissible-rate oracle, exact extent/count,
  budget and max uint32/invalid inputs checked. Synthetic distribution,
  not a performance result.
- python /tmp/macro15b/mesa.py: EGL surfaceless Mesa 25.0.7-2
  llvmpipe GL 4.5, GLSL 330 core fragment harness. Exact body and TUV/
  FETCH0/RETURN definitions, RGBA32F texture readback.
  PASS 135280 output pixel groups: 1x1, 7x5, 13x9, 257x131,
  each rate 2/4 and both target orientations. All HDR RGBA averages
  matched exactly, including values above one. This is an isolated
  software shader execution, not integrated PRISMA/Renderer3D or
  native Metal/Vulkan acceptance.
- Full checkout unavailable: git ls-remote failed DNS for github.com.
  Full repository compile, CTest, catalog generation/check, feature
  audit, hardware captures, measured frame cost, merged-tree Mac quick
  gate NOT RUN. No synthetic scene captures.

Focused configured BUILD_VOLUME verification:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_screen$' --output-on-failure
python3 tools/skills/catalog.py check
```
For a full scene acceptance use compatible High/HDR with canonical
temporal/upscale and unsupported scene effects disabled, select
AIVERSE_MACRO_SSAA=2 or 4, verify real internal dimensions and
macroRasterResolved, compare captured thin ordinary occluders, grain
boundaries and UI output against native mode; measure GPU time and memory.

## Next
Stage 15C: local bounded tile producer for exact frontmost sample
visibility and same-ray composite MACRO hits; consume Stage 15A's
stamped resolve and retain per-sample depth. This whole-view path does
not supply stamped per-site owner tokens, does not yet verify STRATA
microgeometry parity and does not guarantee removal of temporal flicker.
Do not claim the feature ready or a GPU performance win from these
isolated checks. Preserve genre-independent ownership and the existing
PRISMA temporal pipeline for future temporal integration.

## Independent verification and native fixture

- At `a816718ac6487be71d4a1d3e0caa212b56419f82` independently copied
  the exact planner header (1894 bytes, FNV-1a 1425580800) and box body
  (307 bytes, FNV-1a 1676503449); both hashes matched.
- `clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15b/verify.cpp -o /tmp/macro15b/verify && /tmp/macro15b/verify`:
  PASS 200480 plans (192406 native, 7111 rate 2, 963 rate 4), including
  480 boundary combinations and malformed input/transactional output checks.
- Independent `python /tmp/macro15b/mesa.py`: EGL surfaceless
  Mesa llvmpipe GLSL 330 core and GLES 300 fragment harness with the exact
  integer-fetch box body. RGBA16F source and output, 1x1, 5x3, 65x67,
  128x95, 1025x7 extents, rates 2/4, both Y orientations. PASS 20 cases
  and 94824 output pixels per profile, 189648 total, exact RGBA match.
  This exercises the isolated shader, not full engine/GLES admission.
- Commit `573badd95afd3022c4634c4d290b681c38d8dd34` extends the existing
  `tests/render/prisma_compositor_metal.cpp` fixture with a separate
  `AIVERSE_MACRO_SSAA_GPU` mode. It uses actual depth-tested HDR raster
  draws at odd 65x67 output size with 1x/2x/4x and budget downgrade to
  2x/native. Compares asynchronous RGBA8 output with the analytic native
  linear-colour reference and checks a later farther draw remains hidden.
  No new runner, no reduced mixed-depth attachment. Fixture added,
  native build/execution NOT RUN.
- Manifest updated at `32e8667281d14347ade0eef6f3afafc94da71573`.

Run the optional native acceptance in the configured Mac build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_prisma_compositor_metal
AIVERSE_MACRO_SSAA_GPU=1 AIVERSE_HDR=on ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^prisma_compositor_metal$' --output-on-failure
```
This verifies the raster/PRISMA target and resolve route when executed,
not a scene containing actual MACRO grains or STRATA. Full integration
and measured runtime cost remain open.
