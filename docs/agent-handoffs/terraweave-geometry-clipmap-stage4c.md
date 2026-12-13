# TerraWeave Geometry Clipmap — stage 4c handoff

Branch: feature/terraweave-geometry-clipmap-20261130
Previous stage: 0d819702c4da09c849b318543139c6846b3cdcd7

## Implementation

- f6b7b3480617455c1406eec377a12557db9f22bb — GeometryClipmapSeamTransition.h, bounded profile correction, edge triangle subdivision and spatial morph reference.
- 1ebf4f09666a9614e24c86a4dd0b7b9fad05c12c — masked plan transition replacement and costs.
- 2998b2d251c535f9e304e3b5ec1f26c798bb7060 — exact unmorphed adjoining lattice heights for CPU transition meshes. This source revision includes the 144-byte masked-morph ABI (GeometryClipmapDrawData.h blob 169afb0cda205ec3a31ba624f06dc515f134bdda) and matching GLSL/MSL mask phase.
- 8325b0401d0f0320db0e318241ffb22ca7d1d345 — transition GLSL/MSL vertex paths.
- a72e3fc0e3ca467e18f41d0156c933c9b13c4650 — bounded immutable transition buffer pool, pre-pass publication, color/depth draw, capture/fence lifetime.
- 7e39b5cf92ff9300178623e908bd5e4efb60046c — Renderer3D callback registration gated on prepared resources.
- aaab30436444d6e7c41380e56ff962b7015a1d4d — native transition/morph/area test source.
- 05c0bb227884ad7872912907f6d5d633b9d70543 — mock RHI transition lifetime and pass tests.
- 8f2b414b55b26285cd5c08a06ec3fd0d77886602 and 97aef9fcb8b13b784fc4ef6c8e5c55f46248725c — docs and TerraWeave skill.

## Architecture / API

GeometryClipmapTransitionSettings is opt-in. Exposed regular clipmap
tile edges can be corrected to complete neighboring fallback mesh
profiles only with equal corner heights and a bounded discrepancy at
every profile breakpoint. Unknown, malformed or excessive corrections
retain fallback. Replaced blocks are removed from the original immutable
index ranges and their actual triangles subdivided at target-profile
knots. Exact X/Z area and winding are preserved; protected cave and flat
tiles retain their original presentation owner. No authoritative state,
terrain physics, navmesh or persistence changes.

Compatible masks support a spatial coarse-height morph pinned to tile
borders and parent lattice samples. The GLSL/MSL ABI is now 144 bytes.
A mask requiring CPU-generated transition strips deliberately uses
unmorphed heights to avoid CPU/GPU morph discrepancies along its
adjacent immutable lattice. Temporal camera snap continuity is not
implemented by this spatial morph.

GeometryClipmapGpuRenderer::prepareMasked publishes immutable seam
VB/IB before callbacks register. Each bounded slot retains the mask
identity and is charged to the shared Device budget. CPU leases and
real GPU completion fences protect reuse/reallocation. Identical
immutable meshes may retain their allocation. Failed partial allocation
is unpublished until safe reclamation. drawMasked rejects unprepared
transition geometry before drawing regular blocks. Both color and
sun depth use the same transition geometry. No allocation inside
draw callbacks. The renderer remains diagnostic and opt-in.

## Verification

Executed independent JavaScript geometry oracle:
- 400 triangle subdivision cases, 2200 emitted triangles, 1800 inserted
  knots; exact area, winding, edge multiplicity, original edge retention,
  budget refusal and integer split-coordinate reconstruction.
- 360 profile correction-cap cases checked against dense samples.

These are mathematical checks, not execution of repository C++ or GPU
shaders. Extended C++ test source in geometry_clipmap_masked and
geometry_clipmap_gpu_contract. Native build, CTest, catalog and feature
gates, GLSL/MSL compilation and real Metal/Vulkan/GL/GLES captures:
NOT RUN. Direct git ls-remote in the container still fails DNS for
github.com; repository changes made through the authenticated connector.
No measured performance claim or production acceptance.

Focused Mac verification, using the existing compatible configuration
on BUILD_VOLUME:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_geometry_clipmap_masked_test aiverse_geometry_clipmap_gpu_test aiverse_terraweave_review_fixes_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^(geometry_clipmap_masked|geometry_clipmap_gpu_contract|terraweave_review_fixes)$' --output-on-failure
python3 tools/skills/catalog.py check
```

These commands were not executed here.

## Remaining work

Whole-cell coverage only; corner-incompatible and missing boundary
profiles remain fallback. No simultaneous morph of CPU transition strips,
no temporal snap continuity, no production material/control map or
PBR/receiving-shadow/GI/RT/motion/capture parity. Native raster seam
acceptance, GPU lifetime stress and profiling remain required. Next:
Stage 5 Terrain Control Map and production material integration; keep
default terrain rendering unchanged until actual acceptance. No main merge.
