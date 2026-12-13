# TerraWeave Geometry Clipmap — stage 6a handoff

Branch: feature/terraweave-geometry-clipmap-20261130
Previous stage: 5f9ac03ff5b5969b8c988ab64387f3f4d6a4a7d8

## Source commits / changed files

- abae21b3901a8b25888ccc5ed800a309e438c839, 2eed42d7effdee540a571edbe5fdcaa5d98e4327 — TerrainControlDisplacement.h: material-owned linear height mips, periodic filtered sampling, height blend, resolution fade, pinned seam displacement, toroidal snapshots and weak material identity.
- 238227fc077f04bf14c40a8c167df7641f45802e — GeometryClipmapGpuRenderer.h: optional displaced atlas publication, full refresh, shared geometry passes, conservative culling and preflight.
- bfc3cb8a09b8dba66f87fbfe9a34b9920390131e, e9c152295980173bfa816f213a03ce1379f08b86 — Renderer3D and TerraWeave hybrid diagnostic ownership gates.
- f9f4ec67972fd525752346951aae31c26c4acb37, a98095a5e4820b9fdac5ed11e013c9d7b4c9722f — GeometryClipmapSurfaceSource.h and exact height-cache identity.
- f841fff6d3982eba00c2c12ae430d89a45aa7c03 — validate actual boundary pins before combining height payloads.
- a1fc6beb50768b5dde4936329519decac0de369c — existing MACRO ScreenSurfaceVertex-compatible projection adapter.
- 727465b00b306f5f76cdc4e38cf98ccd6d85e92c, 5983a85acd98afd93baa81934e2b79e240f79ed5 — native regression source for actual R32F upload, same color/depth atlas, seam refusal, surface projection, canonical restoration and lease/budget checks.
- 52898efa8e50c13290f3000f668bb635b1e9bec3, d45d10a84b7a2a172c132940581d9457d7a62bd3 — docs and TerraWeave skill.

## API and ownership

TerrainControlDisplacement consumes the current PBR publication, same
source/observer/control revision, and host-provided immutable linear
UNORM8 scalar height mip chains for each populated palette slot.
No GPU readback, duplicate material loader or authoritative height
mutation. Per-slot amplitude is bounded to 0..10 metres. Use canonical
rotation, scale, detile hash and height blend; CPU periodic bilinear/
trilinear height sampling uses world-centimetre coordinates. Fade
geometry displacement as the lattice approaches two samples per repeat.
Material/normal data not resolved in CPU assets requires the normal path.

GeometryClipmapDisplacementLease carries bounded float offsets in the
existing physical toroidal atlas order. Pin outer and inner ring
boundaries, terrain ownership tile edges and near-control window edge;
no displacement outside near exact controls. Validate finite amplitudes,
actual seam pins and full canonical batch before combining. Optional
lease on GeometryClipmapGpuRenderer::prepare uploads combined R32F
heights into the existing slots. Exact lease reuse is possible; changed
displacement or restoration to ordinary height requires a full refresh.
Use weak material identity in geometry-cache snapshots to avoid retaining
every material atlas slot. Actual color/feedback callbacks retain their
material. All color/depth/feedback passes consume the same geometry;
spatial morph disabled on displaced path. Corrected CPU transition mesh
masks rejected until compatible displacement exists; ownership tile span
must agree. Culling expands by max offset plus rounding. Existing
coverage and preflight gates retain original terrain on refusal.
Physics, Earthworks, navmesh and collision remain untouched.

GeometryClipmapSurfaceSource visits actual full/masked index ranges and
replacement triangles from a current GPU owner/height source. Refuse
stale/foreign leases, active nonzero morph and overbudget before visits.
Use exact combined height samples and derive triangle normals.
geometryClipmapProjectedTriangle fills a caller's MACRO-compatible
ScreenSurfaceVertex members (position, normal, tangent, clip, actual
material UV chart). This is a read-only CPU reference and no persistent
mesh or point cloud; not proof of GPU frontmost visibility. The canonical
MACRO implementation resides on feature/macro-microgeometry-20261130
and was inspected, not copied/merged. Use its actual ScreenGrid,
sampleProjectedTriangle, makeScreenPoint, shared material profile and
native raster replay after branch integration. Mixed/detiled controls
need per-sample material resolve.

## Actual verification

Independent JavaScript numerical reference executed:
- 216 nested plans, 1,613,664 toroidal lattice vertices.
- 1,014,209 pinned vertices; 599,435 nonzero candidate vertices.
- 50,976 shared adjacent ring vertices.
- 240 mip samples, 2,160 periodic sample comparisons.
- 62,208 bounded height blend cases.

All passed in the mathematical oracle; NOT execution of repository C++
or shaders. Added native geometry_clipmap_gpu_contract mock source for
actual combined upload, color/shadow atlas identity, exact seam pinning,
invalid seam rejection, selected triangle/projected frame, canonical
restoration and fence-safe resource ownership. Those tests NOT RUN.
Current container git ls-remote explicitly failed DNS ("Could not
resolve host: github.com"). Source changes committed through authenticated
GitHub connector. Native CMake, CTest, catalog/feature gates, actual
GLSL/MSL compilation and real Metal/Vulkan/GL/GLES rendering and
performance acceptance: NOT RUN. No measured performance claims,
default production switch, MACRO GPU integration or main merge.

Suggested focused Mac verification (not executed here):

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_geometry_clipmap_gpu_test aiverse_terrain_control_map_test aiverse_geometry_clipmap_masked_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^(geometry_clipmap_gpu_contract|terrain_control_map|geometry_clipmap_masked)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: Stage 6b

Integrate canonical MACRO branch with the existing selected surface
contract and common material profiles; screen-resolution-driven
samples, no separate authored micro mesh. Use actual selected draw
replay and all scene occluders, not approximate CPU visibility.
Normal-derived relief, adaptive tessellation/subdivision, simultaneous
seam displacement and spatial/temporal morph, submicron relative
precision, production asset loading/scheduling, full-pass parity,
Studio/MCP/project persistence and native GPU/visual QA remain pending.
