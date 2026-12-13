# MACRO Stage 18B2b1 — native materials and portable STRATA

Branch: `feature/macro-microgeometry-20261130`; observed parent: `299a3291fa6f88f23911470d98405fef612b8295`.
Stage 18B1 and 18B2a user-reported real Metal passes remain historical evidence.

## Delivered
- Separate native material/STRATA fixture using the real renderer and
  existing lease/retirement owners; original passed tests unchanged.
- Create a periodic normal chart, upload it, pin its certified source
  generation, use the actual resident normal bake and exclusive
  ModelImageUploadTransaction. Require one published image, same pending
  and resident chart reused, reject stale physical/normal parameters.
- Explicit material caps: Base vs Macro1 colour only, Macro2 normal-derived
  height, Macro3 composite height + grains. Require real positive native
  depth changes, encoded 2x2/4x4 local work, byte-identical native depth
  during local composition, no outside-tile writes and real composite HDR
  changes. Smooth height-only sampling may preserve identical FP16 colour;
  its depth advance and local encoding remain mandatory.
- Cap downgrade/promotion, stale scale fallback vs explicit absent chart,
  odd 97x95 viewport, camera retirement and recreation; save native PNGs.
- PortableSource stages exact source-index parent/leaf frontiers and
  borrows original vertex/texture allocation. Two/four distinct selected
  primitives, native parity to original source, actual granular local
  replay at both frontiers and selected replay command count checks.
- Add independent CTest/build stage in the Metal focused runner.

## Changed paths
- `CMakeLists.txt`
- `tools/macro/acceptance.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `tests/render/macro_renderer_materials_metal.cpp`
- `docs/handoffs/macro-stage18b2b1-materials-strata-metal-2026-12-01.md`

## Targeted Mac run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --config Release --parallel 8 --target aiverse_macro_renderer_materials_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -C Release -R '^macro_renderer_materials_metal$' -V --output-on-failure --no-tests=error
```

## Verification and limitations
New source and build integration authored; full native compile, CTest,
GPU execution, image inspection and catalog check NOT RUN. The fixture
uses explicitly changed authored caps, not automatic distance-based
logical tier switching, and waits only between diagnostic captures.
Positive normal relief region, exact frontiers and test thresholds are
fixture design choices; hardware results pending. Portable STRATA here
is CPU-selected, exact triangles, no simplification/streaming or
GPU-authored Vulkan indirect claim. Source inspection identified a
combined derived-relief/STRATA limitation: PortableSource marks image
aliases borrowed, while resolvedHeightReliefTexture rejects arbitrary
borrowed derived images without an owner lease. Do not weaken the
guard or claim this combined path passes. Stage 18B2b2 must resolve the
source-owned alias provenance/lifetime and test it separately, plus
remaining platform/visual/merge gates. release_ready=false; no terrain
changes or main merge.
