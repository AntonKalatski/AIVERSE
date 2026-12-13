# TerraWeave Geometry Clipmap — stage 2 handoff

Branch: `feature/terraweave-geometry-clipmap-20261130`

## Source commits

- 78e3b7c91328bd9eae402907a26723db41f82cea — shared height pages and toroidal upload batches.
- 8f1f3f812aaeb9d4006d04dde4187f68aebf6e7a — revision rewind and payload validation.
- ae7ef4ab9a86089baea9d11a478e817c9d1fea62 — Earthworks source adapter.
- dd6e274de8327f27f98e634f42b6cf224ee96087 — checked RHI upload bridge.
- 00c5da3192d71e50e108acf817d84ff48f656bb6 — CPU regression test source.
- d8489cccc4a9585e8236204f2d1ab83a1c9d8306 — CTest registration.
- f22601ab655944e8a50b2e50ef2f5c40f0ab914d — native API documentation.
- b15328346d61bcd0d09816115482082937c811ca — existing TerraWeave skill update.

## Files and API

- engine/render/GeometryClipmapHeightCache.h: GeometryClipmapHeightPages,
  advance, prepareGeometryClipmapHeights, publishGeometryClipmapHeights.
- engine/world/TerraWeaveClipmapHeightSource.h: makeEarthworksClipmapHeightPages,
  advanceEarthworksClipmapHeights, earthworksClipmapDirtyRect.
- engine/render/GeometryClipmapHeightRhi.h: geometryClipmapHeightTextureDesc,
  publishGeometryClipmapHeightTexture (borrowed dedicated texture).
- tests/geometry_clipmap_height_test.cpp and CMakeLists.txt.
- docs/terrain/geometry-clipmap.md and skills/world/aiverse-terraweave/SKILL.md.
- feature manifest and explicit API policy updated in the stage close.

No source-of-truth change, simulation, collision, navmesh or default renderer
changes. World height cache is shared, window/texture is observer-local.
Changed levels use a bounded mask, not a fully optimized stripe-only planner.
R32F metres may lose centimetre precision at extreme elevations. Budget
exhaustion defers publication rather than incrementally exposing a partial atlas.
Actual RHI texture lifecycle/lease and draw integration are still pending.

## Verification

Executed independent JavaScript algorithm mirror: 60 cases across all five
supported sides 17/33/65/129/257, positive and negative scroll, wrap, jump,
overlapping dirty rectangles, coverage and exact expected sample values.
280,946 updated texels checked in this independent model. This is not a
compiled C++ test or GPU acceptance. No measured performance numbers.
C++ compilation/CTest, catalog check, feature gate and hardware GPU NOT RUN:
no native checkout here (git ls-remote failed DNS); connector source commits
only. No fabricated evidence report.

Mac focused verification, after feature implementation or when requested:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_geometry_clipmap_test aiverse_geometry_clipmap_height_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^geometry_clipmap(_height)?$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next stage

Stage 3: establish atlas resource owner with GPU and captured-reader leases,
bounded allocations and nonblocking reuse; RHI immutable lattice and index
buffers; portable GLSL/MSL vertex height lookup with camera-relative origin,
conservative bounds, real color/depth/shadow draw path and temporal morph.
Then hybrid coverage selection for flat quads, Caverns and STRATA, plus control
maps/material palette, displacement/MACRO, Studio/MCP and real visual acceptance.
Keep old terrain fallback. Feature remains in-progress and must not merge yet.
