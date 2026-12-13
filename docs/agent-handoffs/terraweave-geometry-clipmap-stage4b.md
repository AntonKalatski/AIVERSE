# TerraWeave Geometry Clipmap — stage 4b handoff

Branch: feature/terraweave-geometry-clipmap-20261130

## Implementation commits

- 51c4ca450f4b481b348a34c666c7b3b46e23667c — GeometryClipmapBlocks.h immutable block ranges.
- 7dd141bff6bc4f3d6244b7c8dc71427b59ebd4b3 — GeometryClipmapMaskedCoverage.h, full-tile area and exposed-seam certification, bounded selection.
- 48cf85d9f145ef82ad2db3f25518bdfded258ed3 and 580357cbe8678702fa7b1c37cb9273278963846c — shared immutable GPU range draws and existing Renderer3D diagnostic callbacks.
- c869597cbd5f27b6c5815ea7fd923e3d8d74fa32 — actual visual TerrainPatch certificates.
- 982a585237dba3f558e819adbf58247b4c03e97e, ac94dfde26344f97894b38efb7ce0d1c33201d0d and b9b3aa9d5f36014107cb995b160c560b70d15734 — resident metadata, sparse authority identity, guarded certified surface-group routing.
- 4e9572b1ae40672dfb014832d9253bb4906a2239 — native explicit/sparse masked diagnostic bridge.
- ff0dc108887de8561d37a1dca900bbfb98f9e222, 9c3831f632f8ff3536c9ba73d188a3ca26e654a7, f55376bbe4d5418c20edfaa89b1f2851c6dd7273 — masked CPU test source, CTest registration and seam mismatch assertion.
- 6948146971ae2647f9854f14107b9edc3df51fc0 — mock GPU immutable range and frustum test source.
- 0b18ab7a312759d5764a3f72aecaf20b4d61ae65 — native terrain review regression source and actual roster extraction.
- 0fa4acd3d9b69927ec6fb8f5672ffd6dfc0e766d — shader-matching float conversion for conservative frustum bounds.
- 6248942816516bb48545a66a0fcbc09b58428e0d and 5e0a6f2e54737a56ae81aafca2c0b13478958e20 — API docs and skill.

## Architecture / native API

GeometryClipmapBlockTemplates reorders, but does not duplicate or change,
the existing oriented triangles into two-cell immutable index ranges.
planGeometryClipmapMaskedCoverage selects whole terrain cells only after
exact X/Z area and exposed edge/corner profile certification. Protected
interior cells retain their original meshes; explicit emptiness remains
empty. Missing or incompatible fallback profiles remove affected candidates.
Auto compares exact triangles and contiguous index runs; no GPU timing claim.

GeometryClipmapGpuRenderer::drawMasked uses the same five GPU index buffers,
shared lattice, existing atlas lease and pass-specific VP. Each contiguous
run trims invisible leading/trailing blocks; interior invisible blocks may
remain to avoid extra draws. Bounds enclose actual unmorphed vertex heights.
Masked path deliberately disables morph. Default full-ring path retains
its spatial morph.

TerraWeaveClipmapTileCertificate captures actual visual edge profiles at
patch publication; the regular grid is checked against its triangles.
Sparse occupancy extraction borrows those profiles at the current barrier;
unknown occupied/unloaded cells are not empty. Native masked draw requires
explicit diagnostic and exclusive owner proof. Certified Caverns groups
additionally require current surface/rim/volume ownership; unchanged
uncut samples must match the original Earthworks patch. Clipped tiles
are never suppressed. No changes to authoritative physics, ECS, NavMesh,
grass, global replacement roster, persistence, or default renderer selection.

## Verification

Independent JS geometry reconstruction executed: 25 variants, 693408
triangles, 87787 immutable blocks, 162 camera/grid cases and 45900 complete
tile boundary interval checks. These are mathematical checks, not compiled
C++ or GPU execution. Source tests geometry_clipmap_masked,
geometry_clipmap_gpu_contract and terraweave_review_fixes added/extended.

Container git ls-remote failed DNS for github.com. Source commits were
made through the authenticated repository connector. Native CMake, CTest,
feature/skill gates, actual hardware Metal/Vulkan/GL/GLES rendering and
performance acceptance: NOT RUN. No performance numbers or main merge.

Suggested Mac focused build targets, using the existing compatible
configuration on BUILD_VOLUME:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_geometry_clipmap_masked_test aiverse_geometry_clipmap_gpu_test aiverse_terraweave_review_fixes_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^(geometry_clipmap_masked|geometry_clipmap_gpu_contract|terraweave_review_fixes)$' --output-on-failure
python3 tools/skills/catalog.py check
```

These commands have not been executed in this stage.

## Remaining work

Compatible whole-tile masked seams only; no generated transition strips for
incompatible profiles or partial-cell triangle clipping. Need a stage 4c
transition solution and masked temporal morph, actual GPU/cave visual
acceptance, and performance evaluation of per-view CPU planning and patch
certificate generation. Then stage 5 Terrain Control Map and production
PBR/material integration, pass parity, Studio/MCP and final gates.
