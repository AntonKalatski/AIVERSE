# MACRO — Virtual Microgeometry

## Custom project surfaces

Use `macro_surface_validate {graph}` to inspect the metric profile and direct graph eligibility before writing. An evaluation of `bakedOnly` includes the reason. A `surfaceRay` result describes compiler support, without guaranteeing the active renderer uses that path. Save with `macro_surface_save {name, graph}`. On update include the unmodified `expected` graph from `texture_graph_get`. Reopen through Texture Graph or MCP. This publishes an editable project asset without changing the built-in template catalog or the active material. Bake the saved graph with `texture_graph_bake_set` and create a material via `texture_graph_material_variant` with `macroSurface: true`. See the MACRO skill for the complete sequence.

## Metric surface starters

Choose a graph from `macro_material_templates` and keep its physical tile dimensions when assigning UVs. Each graph provides a procedural signed height field and a matching physical normal. The base material still supplies colour, roughness and optical properties. The 256 px bake is a fallback. The native SurfaceRay program evaluates the graph directly.

| Starter | Repeat in mm | Relief bound in mm | Structure |
|---|---:|---:|---|
| macro_concrete | 32 × 32 | 1.2 | Aggregate and air holes at two scales |
| macro_brick | 24 × 12 | 1 | Fired face, fissures and pits within one brick |
| macro_asphalt | 64 × 64 | 3 | Angular aggregate, fine grit and voids |
| macro_plaster | 12 × 12 | 0.5 | Fine stipple and trowel marks |
| macro_leather | 8 × 8 | 0.32 | Uneven cells, creases and pores |
| macro_cork | 16 × 16 | 0.9 | Elongated cavities and flakes |
| macro_paper | 4 × 4 | 0.05 | Short crossing fibres and fine pits |
| macro_rubber | 4 × 4 | 0.12 | Shallow mould texture and sparse scuffs |

The tile dimensions are starting values. Keep an integral count of sites in each axis. For grains, pores and flakes, jitter 2 spreads centres over the whole cell. The other masks retain a maximum jitter of 1. Existing presets keep their original values.


Status: Stage 18A strict focused acceptance runner and native fixture evidence; opt-in only, native scene/visual/performance release gates pending.
A virtual grain lattice allows materials such as sand, snow, dust, soil, gravel,
crystals, rust and other microgeometry to use a bounded, camera-dependent representation.
The design is genre independent, works in an arbitrary local surface frame, and
does not create an entity for every grain or a parallel physical world.

## Material-driven activation (owner proposal, accepted design direction)

Keep the existing mesh and PBR material assets as the canonical source. MACRO is
an opt-in extension of the material, not a second model or a required point-cloud
asset. Store a stable profile reference, seed, physical grain dimensions, packing,
height/displacement limits, shape palette and response parameters. Reuse existing
material UV transforms and texture/Shader Graph owners. The optional density,
height and type masks are scalar data, not sRGB colour. Existing base colour,
roughness, metallic and normal textures still control the base appearance.
No automatic classification from RGB alone: texture-only inference cannot
establish real grain scale, thickness or physical composition. Asset tooling may
suggest a profile, but untagged/unsupported materials render exactly as before.

Material binding is per primitive/material, using a stable instance/surface
identity and metric surface coordinates. Mesh UVs sample textures; they are
not necessarily a physical length or unique identity (overlaps, seams, tiling).
Use a canonical surface chart/patch mapping with stable cell coordinates and
local tangent frames. Terrain/planet owners supply canonical body and surface
mapping; arbitrary curved mesh sampling and seam ownership must be implemented.
Do not place independent grains twice on shared chart or tile boundaries.

Select representation from projected grain size, view and quality budget:
aggregate base material -> procedural normal/height detail -> point/surfel
-> analytic microgeometry. Per-pass LOD, hysteresis and a stable
spatial transition avoid frame-to-frame popping. These transitions are planned,
not present in Stage 1. Near detail uses the source PBR evaluation plus grain
variation; conserve coverage and approximate reflectance/roughness as detail
is removed. Do not double-add the original normal-map relief or lighting.
Keep the base surface as a coverage/depth fallback (including all budget or
residency failures); establish one depth/coverage ownership per patch and
consistent shadows/reflection/velocity handling. Do not simply blend two opaque
depth-writing surfaces or coplanar layers. Unready/unsupported paths retain the
original mesh and material. GPU generation/culling is bounded per scene and view,
not proportional to the entire virtual lattice; profile sharing and streamed
textures are preferred to per-grain assets. Mobile can use the same material
with normal/height detail only.

Implementation sequence: material/profile schema and persistence, per-primitive
binding with validated surface frames and texture sampling; scene budget and
CPU/GPU descriptors; actual Renderer3D/RHI paths and transition/shading tests;
Studio authoring, import and Shader Graph integration. Current Material in
engine/render/Model.h owns baseTex, mrTex, normalTex and UV transform; extend
that ownership rather than introducing a competing material system.

## Unified detail ladder (Stage 03 naming contract)

Canonical public names, closest/highest detail first:

- macro3: finest explicit microgeometry (Analytic: ray/volume or analytical surface intersection, with independently refined virtual points). No micro-mesh.
- macro2: intermediate detail (initial reference intent: Surfel).
- macro1: first explicit microgeometry tier above the base (initial intent: Point).
- lod0, lod1, lod2, ...: the existing ordinary mesh LODs, unchanged.
- strata: the alternative base mesh route with independently selected virtual
  geometry clusters, not an additional fixed LOD index.

The ordinary ladder is macro3 -> macro2 -> macro1 -> lod0 -> lod1 -> ...
The virtualized ladder is macro3 -> macro2 -> macro1 -> strata.
MACRO is an overlay of logical detail on the selected source surface, not a
second independent whole-object LOD system. The base route (ordinary LOD or
STRATA) still supplies the substrate and canonical surface mapping when MACRO
is active. STRATA may select mixed cluster levels while MACRO independently
selects mixed detail per surface patch/material/view. Do not equate Aggregate
with lod0: it means the current base route retains responsibility, which may
be lod0, any other lodN, or strata.

The initial reference thresholds use projected grain diameter in pixels:
macro3 >= 8; macro2 >= 2 and < 8; macro1 >= 0.5 and < 2;
below 0.5 return to the selected base route. Thresholds are configurable,
not measured defaults. Logical tier names are stable, higher macro number
means finer detail; do not infer draw topology from the tier number.
Representation (Analytic/Surfel/Point/Aggregate) is a separate internal execution
choice. Backends may use equivalent validated techniques; quality/budget/
residency limitations may choose a coarser tier or base. No fixed world-distance
switch; independent views, projection, physical grain size, hysteresis and
coverage-preserving transitions determine the eventual production choice.

Expose the effective macro tier and base route separately in diagnostics
and Studio (e.g. macro2 + lod0, macro3 + strata, lod2, strata). A future
authored tier extension must define its order explicitly and preserve existing
IDs. Do not repurpose existing LOD or STRATA metadata or add a competing mesh
LOD owner. Base-only and unsupported materials preserve legacy behavior.

Stage 03 reference API maps Representation to DetailLevel (Base, Macro1,
Macro2, Macro3); detailLevelName returns canonical lower-case labels. "base"
is a neutral internal routing label, not a new artist-authored mesh LOD.
Actual base route integration, tier transitions and render diagnostics are
still pending.

## Stage 1 native API

`#include "engine/render/Macro.h"`, target `AIVERSE::macro` (in-tree).
`aiverse::render::macro::Patch` is a read-only render snapshot: canonical surface ID,
absolute cell origin, power-of-two side length, profile, and local tangent frame.
One virtual grain per lattice cell; up to 32768^2 = 1,073,741,824 per patch.
`sampleGrain` is an O(1) CPU reference sample; identity is the tuple of surface ID,
seed and absolute lattice cell, not a 64-bit hash alone. Repartition and rebase
preserve attributes when the owner preserves this tuple and the cell scale.
Positions are local patch metres. The caller must handle curved surfaces,
surface discontinuities, render-origin precision and patch lifetime.
`planView` accepts per-pass matrix, camera, projection scale and budgets.
It returns disjoint quadtree regions, not draw calls. Each grain belongs to a
culled, aggregate or explicit region; each explicit region uses Point, Surfel
or Analytic. Aggregate retains the source material. Defaults .5, 2, 8 pixels are
starting thresholds, not profiled quality settings. A conservative bounding
sphere determines visibility and projected size; refinement is bounded by
node, region and explicit-grain limits. Unrefined regions fall back to aggregate.
It does not generate a billion particles, simulate them or render them.

```cpp
#include "engine/render/Macro.h"
using namespace aiverse::render::macro;
Patch p;
p.surfaceId = 42; // stable ID provided by the owning surface
p.sideCells = 32768;
p.profile.seed = 13;
ViewConfig view;
view.frustumCull = false; // reference example only; runtime uses actual pass matrix
view.orthographic = true;
view.pixelScale = 20000.f;
view.maxExplicitGrains = 4096;
ViewPlan plan;
if (planView(p, view, plan)) {
    // Consume metadata only. Renderer integration is NOT implemented.
}
```

## Material-driven virtual detail (design decision, not yet implemented)

Ordinary mesh/STRATA assets remain the source geometry on disk. A material may
opt in through a shared MACRO profile reference; an unannotated material follows
the existing renderer path. Store the profile, seed, stable surface chart IDs,
physical grain size/distribution, shape family, coverage, height range and map
bindings, not explicit grains or a duplicate mesh. Profiles may be reused across
many materials and instances. The host chooses whether instances share or vary seeds.

At visible source patches, obtain position/normal/tangent and canonical material
coordinates (UV with actual metres-per-UV metric, or stable object/surface-space
mapping for terrain and planets). Resolve existing material textures and Texture
Graph outputs through their owners. BaseColor determines linear grain tint;
height determines displacement; density/masks determine presence and mixtures;
roughness/metalness and optional shape channels affect appearance. Normal maps
supply orientation/detail, not actual height. An RGB image alone cannot recover
unique microscopic structure. Authored profiles or inferred, explicitly accepted
presets are needed for physical scale and material semantics. Respect texture
color space, transforms, mip/residency, material boundaries and UV seams.
No camera/world-origin-dependent random seeds or automatic per-frame texture classification.

Select an aggregate BRDF/base-surface response for subpixel grains, point/surfel
representations for resolvable grains, and analytic volumes or implicit surfaces for close-up grains. Use projected physical diameter, per-view
hysteresis, filtered stochastic transitions and global GPU time/memory/primitive
budgets. Preserve coverage, energy and depth across LODs; the base surface
continues to provide substrate, silhouette and collision, but must not duplicate
explicit microgeometry shading. Preserve existing PBR, shadow, reflection and
multiview contracts. Missing textures, disabled MACRO or unsupported platforms
retain the ordinary material without holes.

Generate only selected pages near visible surfaces (GPU preferred, bounded CPU
fallback); use stable grain keys and optionally cache disposable pages in VRAM.
Keep texture sampling and graph bindings in the existing renderer/texture
residency owners. Start with rigid meshes and terrain; skinned/deforming meshes,
planet chart seams, runtime material changes and physical ECS-driven dirty
regions require explicit acceptance cases.

## Stage 04: normal-first material reference

Material-driven MACRO is opt-in. The normal map is the primary orientation
and relief source; the existing material, texture transform, normalScale,
texture residency and graph pin ownership are unchanged. No unique geometry
can be inferred from normal data alone: metric scale and a maximum signed
relief range must be authored. Three modes:

- normal (default when opted in): reconstruct a periodic height field
  from tangent-space normals by least-squares integration of slopes.
- normalHeight: use explicit linear height R as signed displacement,
  mapped from [0,1] to [-maxDisplacementMetres,+maxDisplacementMetres].
  The normal remains the orientation source.
- granular: normal-driven height plus canonical seeded grain samples,
  physical grain sizes and deterministic density. Does not simulate mass.

In glTF/GLB, the existing Material owns the optional block:
```json
{
  "normalTexture": {"index": 0},
  "extras": {
    "aiverseMacro": {
      "version": 1,
      "mode": "normal",
      "tileMetres": [0.25, 0.25],
      "maxDisplacementMetres": 0.003,
      "maxDetail": 3
    }
  }
}
```

The `normalHeight` profile requires `"heightTexture": {"index": 1}`. The
`granular` profile accepts the same optional binding for its substrate. The
authored red channel decodes as `(2 * red - 1) * maxDisplacementMetres`;
the height and normal textures share a periodic material UV chart and extent.
At MACRO 2 the renderer traces the height field. At MACRO 3 it traces the
union of that field and the grains anchored to it. A granular profile without
the binding can use the existing normal-derived substrate. For granular, add
density (0..1) and grain {seed,cellMetres,minDiameter,maxDiameter,maxHeight,
minAspect}; seed accepts an unsigned decimal string or integer.
Off or absent metadata retains the original rendering. Invalid extras,
missing normal texture or missing required height texture warn and leave
MACRO disabled. This is native glTF import support; general material
document round-trip/export/shared profile registry are pending.

Native reference: MacroMaterialBlock.h stores material data,
MacroNormal.h provides buildNormalHeightTile and sampleNormalHeight,
MacroMaterial.h provides parseMaterialProfile, prepareMaterialRelief,
materialViewConfig, configureGranularPatch and sampleMaterialGrain.
The normal integration uses a bounded periodic finite-difference Poisson
solve with conjugate gradients and a zero-mean height convention. It accepts
already decoded linear RGBA8 tangent maps (including decoded BC5 XY), from
2x2 to 512x512, with explicit metric repeat extents. Maximum displacement
scales reconstructed relief uniformly; the original orientation is retained.
Mean slope/DC height cannot be recovered, and a nonintegrable normal field
is fitted approximately. A failed solve preserves the output. The reference
requires repeating tiles, matching normal/height dimensions and CPU source
pixels; no per-frame texture readback. The caller must bake before upload
evicts source pixels, using the existing image owner. No automatic bake/cache
or live material graph evaluation is wired yet. Real asset import should
choose a suitable mip or offline resolution for larger maps and cache by
texture generation, metric, UV convention and profile.

Granular patch bounds include signed relief magnitude; grain hashes remain
stable under rebase and camera changes. The host supplies canonical UV at
the grain centre. Density deterministically removes candidates, not ECS mass.
The per-material tier cap limits macro1..macro3, not base LOD/STRATA.
Static merging and palette batching decline opted-in materials pending a
canonical chart remap. Existing rendering remains unchanged otherwise.

Production work still required: actual analytical relief intersection and
splat/surfel draw paths, mesh/terrain/planet chart adapter, cache/streaming,
scene-wide budgets, view transitions, GPU generation, residual normal
shading/coverage, Studio/MCP and real device verification. The current
stage implements CPU APIs and import data, not a visible renderer.

## Stage 05: shared scene planning and CPU surface candidates

`planScene(span<ScenePatch>, ViewConfig, ScenePlan)` applies one view's node,
terminal-region and explicit-cell budgets to the entire submitted set. It
validates at most 65,536 roots and sorts their conservative near bounds, with
canonical ID/cell/seed tie breaking. It reuses the bounded quadtree reference
per root; this is nearest-root-first, not globally optimal child selection.
Unready, disabled or budget-exhausted roots have implicit base coverage and
consume no terminal-region slot. PatchSelection maps each original input to its
range of regions and statistics; the base renderer never drops such a patch.
A scene plan is metadata only; it cannot authorize replacing the base draw.

`MacroSurface.h/.cpp` adds pure CPU geometry generation:
- configureReliefPatch: regular square grid with metric pitch equal to the
  smaller physical normal-texel spacing. Normal/normalHeight use grid cells,
  not randomized grains. The caller constructs the canonical surface chart
  with that pitch. GrainProfile in this case is only a cell-count proxy.
- SurfaceUv: post-transform periodic UV origin and derivatives supplied by
  the chart owner. The metric check permits rotation/reflection but rejects
  scale mismatch and skew. The owner must use coherent UV mapping at seams.
- buildReliefCells: meshless analytical cell descriptors with four signed
  corner heights, centre tangent normal and periodic UV. Adjacent cells share
  canonical boundary samples. No vertices, indices or tessellation.
- buildGranularRegion: actual explicit candidate records for macro1..3, stable
  density, seed and texture UV sampled at the grain centre; height and normal
  come from the normal/height tile. No per-grain ECS state.
- SurfaceBudget bounds per-call relief cells and grain candidates before
  allocation; the caller must decrement one additional expansion budget over
  all selected regions in a view. Failure leaves output unchanged.

No RHI buffer creation, draw submission, arbitrary curved-chart extraction,
residual normal shading, mixed-resolution stitching or GPU transition parity
yet. Do not remove the ordinary base draw using these CPU candidates.

## Stage 06: owner-mandated meshless deep zoom

MACRO never creates its own Model, vertex/index mesh, triangle topology or
per-grain ECS entity. The original LOD/STRATA surface remains the substrate.
A temporary indexed ModelDraw experiment was withdrawn; historical commits
and handoffs are retained but are superseded by this contract.

Keep screen sample density and physical refinement depth independent:
- MACRO1: point splats; MACRO2: oriented surfels; MACRO3: analytical
  ellipsoid/height-cell intersections with depth and normal evaluation.
- A screen-driven renderer should evaluate visible surface samples, not
  materialize the full world point cloud. Normal-map texels are input data,
  not the upper bound on the number of sampling sites.
- Inside MACRO3, virtual grain surface pages may refine hierarchically even
  when a single grain covers the whole screen. Stable grain-local coordinates
  and a physical minimum detail scale bound meaningful refinement.

MacroVirtualPoints.h/.cpp implements a CPU reference for a rotated ellipsoid
grain. Six cube-sphere charts have an implicit quadtree each; PointCell IDs
store face, depth and two integer coordinates, with the parent grain identity
supplied by the host. A point is generated on demand with double-precision
grain-centre-relative position and analytic normal. No global point array or
mesh is generated. Depth 10 describes 6,291,456 possible sampling sites;
depth 24 describes 1,688,849,860,263,936 logical sites. These are address-space
sizes, not simultaneously rendered or stored points. Physical detail below
the authored minimum spacing is not claimed to be real material structure.

planVirtualPoints performs conservative sphere-frustum rejection and best-first
projected-footprint refinement. It keeps a bounded adaptive frontier, stops
at target pixel size, minimum physical spacing, maxDepth or shared caller
budgets. Default per-call limits are 65,536 frontier cells and 262,144 node
visits, configurable under explicit hard caps. Each face has an independent
chart; adjacent-level samples are not identical, so production transitions
and screen coverage need verification. No occlusion, GPU dispatch, point
splat raster, analytic depth, residual shading or actual visual proof yet.
An ellipsoid is only a reference grain; crystal/microcrack detail needs
material-authored procedural shape fields at meaningful physical scales.

Future GPU work: per-view screen tiles, stable virtual page keys, screen-space
binning/Hi-Z, analytic ray hits and point splats generated in compute or from
invocation IDs. Bound candidates, samples, bytes and time per camera and
preserve the base depth/coverage when any backend cannot complete the work.
Do not allocate a mesh per region or replace the source ModelDraw with another
Model.

## Stage 06B: screen-driven point density

Owner requirement: distribute virtual points over the already selected LOD0
or STRATA geometry, based on the actual framebuffer resolution. A single
magnified triangle may cover millions of sampling sites. The screen density
is not limited by the physical lattice page count, grain count or normal-map
resolution. No replacement Model or triangle mesh, no world-wide point array.

MacroScreen.h/.cpp provides:
- ScreenConfig / ScreenGrid: constant-size descriptor, bounded by a configurable
  sample count; defaults macro1 one per 2x2 pixels, macro2 one per pixel,
  macro3 2x2 samples per pixel. Override with 1, 2 or 4 samples per axis.
  Budget pressure reduces density over the whole view, never truncates the
  last part of the screen. Zero budget keeps the base route.
- screenLocation: random-access pixel/subpixel centre and clipped footprint
  by linear invocation ID; supports odd extents and uint64 sample counts.
- sampleProjectedTriangle: a CPU reference for perspective-correct position,
  material UV, tangent frame, depth and position derivatives on one
  already eye-plane-clipped triangle. Shared edges have one owner. Work
  per invocation is constant even when source geometry extends far beyond
  the viewport. The renderer is responsible for clipping and occlusion
  against all geometry, not only MACRO-enabled materials.
- makeScreenPoint: position and point footprint from the base sample,
  existing material normal and optional signed relief. The renderer must
  resolve the actual displaced depth and coverage. Screen samples are
  transient; canonical material coordinates and virtual grain IDs remain
  separate from pixel coordinates and camera history.

At 3840x2160 and 2x2 samples/pixel, the logical dispatch has 33,177,600
sites; 7680x4320 has 132,710,400. These are potential evaluation sites,
not verified GPU throughput or persistent particles. The default 64 Mi
sample cap reduces the latter to one sample per pixel; the caller can
raise the cap if the device's measured time/memory budget permits.
No full-size point buffer is needed for the grid itself. The production
path should generate/evaluate samples in compute or shader invocations,
tile/bin only where necessary and avoid CPU enumeration. The CPU reference
uses double screen interpolation and rebased float positions; extreme
world-scale precision still requires local origins. Grain-local double
precision in MacroVirtualPoints is complementary, not a second draw.

Pending: actual renderer visibility/material/UV handoff from LOD0/STRATA,
GPU execution, per-material quality gating in the pass, analytic depth,
coverage and temporal stability, device benchmarks and real captures.

## Stage 07: bounded GPU screen evaluation

`MacroGpuScreen.h/.cpp` adds a meshless Metal/Vulkan compute reference
using the existing RHI. The producer owns visible base-surface samples
from the actual LOD0/STRATA view. Each site has position/base depth,
geometric normal, tangent frame, sampled tangent normal, bounded relief,
position derivatives, material UV and material tier cap. A zero cap marks
an ineligible/occluded site. No new Model or geometry buffers.

`GpuScreenEvaluator` owns one compute pipeline only. It accepts a borrowed
storage-buffer batch of at most 65,536 samples, with one shared view budget
for samples and dispatch attempts. No full-resolution point array is
allocated by MACRO. The host chooses smaller batches as needed, retains
the input/output buffers to their GPU completion fence, and orders producer,
compute and consumer. Both Metal and Vulkan kernels evaluate displaced
centres, projected depth, shading normals, point half-footprints, UV and
effective tier. Invalid sites write zero tier. Material normal and height
samples are provided by the existing renderer/texture owner; this kernel
does not fetch material textures itself.

Input/output record sizes are 96/80 bytes, so a maximal batch needs
11,534,336 bytes (11 MiB) of borrowed logical storage; this is capacity
arithmetic, not a measured total VRAM figure. A 64-bit screen grid can
describe up to 2^32 sites while each dispatch uses a bounded 32-bit slice.
The host supplies a camera-relative frame and exact projection. CPU
reference packing and evaluation are provided for parity checks. Explicit
device generation and GPU fence checks reject stale/unsupported work.
Failed encode attempts are charged to the view budget; caller must retain
borrowed buffers until safe even on failure. Shutdown requires the real
resource-idle barrier and never destroys caller-owned buffers.

No actual GPU timing, hardware execution, renderer visibility capture or
point raster/analytic composition is claimed. The output is a point
candidate, not permission to discard base coverage. Next: connect the
existing renderer's visible LOD0/STRATA surface and material evaluation,
resolve displaced depth and coverage without a separate mesh, and validate
on real Metal/Vulkan. Production should avoid unnecessary full-screen
intermediate buffers and fuse evaluation where feasible.

## Stage 08A: material-space colour beyond texture resolution

Owner concern: magnifying BaseColor alone produces blurry colours even
if the screen contains millions of virtual points. A texture is the
low-frequency authored appearance, not an upper bound on MACRO detail.

- Preserve the existing renderer's unlit linear albedo (BaseColor factor,
  source texture, vertex/tint rules, texture colour space and graph outputs).
  Never derive albedo from a shaded screen-colour buffer.
- Generate additional material-dependent bands in canonical metric surface
  coordinates, or in canonical grain-local coordinates at extreme zoom.
  Do not hash screen pixels, current LOD triangles, or transient draw IDs.
  The same physical point must have the same appearance across cameras.
- The authored normal/height maps describe known detail. Procedural material
  profiles or graph fields may extend beyond those maps, but do not claim to
  reconstruct unique unknown real structure. Different material presets
  require different morphology and colour fields (grain mineral pigments,
  fibres, pores, crystalline inclusions), not indiscriminate white noise.
- Filter frequencies by projected footprint; fade unresolved bands, keep
  normalization independent of view, and shade the result using the
  existing PBR material path. A far-view aggregate must retain the authored
  average; actual energy/BRDF conservation and temporal parity require
  device and visual tests.

`AppearanceProfile` is an optional block of `Material::macro` and is
accepted by version 1 `extras.aiverseMacro.appearance`:
```json
{"strength":0.6,"chroma":0.3,"firstScaleMetres":0.002,
 "minScaleMetres":0.0000001,"persistence":0.9,"maxOctaves":20}
```
Default strength is zero: legacy/normal-only materials retain their exact
appearance until the author chooses a profile. Example numbers are
illustrative, not measured sand or stone properties.

`MacroAppearance.h/.cpp` implements a CPU oracle of deterministic coherent
2D value-noise bands, continuous across integer lattice boundaries, seeded
by the material and stable domain key. Screen footprint fades unresolvable
bands. Constant normalization and symmetric colour headroom bound linear
albedo in [0,1] and approximately preserve its statistical mean; saturated
black/white channels intentionally remain unchanged. No per-pixel allocation.
Up to 24 authored bands, independent of MACRO1/2/3 naming, with physical
minimum scale and precision guard. This initial generic field is NOT a
material-specific microstructure library; shapes, pigments, palette mixtures,
roughness/normal/height correlations and live procedural graphs remain to
be implemented. The CPU oracle is not invoked for every screen point.

Pending: GPU/fused shader implementation and parity, exact renderer-owned
visibility/UV/material capture and point/analytic depth/coverage resolve.
A real renderer should evaluate the same material field at the visible
point in the existing lighting pass, not store a separate full-resolution
RGB point cloud or magnify a rendered screenshot.

## Stage 08B: fused procedural colour in the existing PBR path

MacroAppearanceShared.h defines a portable unsigned 32-bit lattice hash,
material/domain seed folding and the 48-byte AppearanceGpuParams U6 ABI.
MacroAppearance.cpp uses the same hash as GLSL/MSL; this supersedes the
unreleased Stage 08A hash. The CPU oracle retains double metric coordinates;
the shader uses ordinary float UVs, conservative derivative/precision
filtering and a 2^20-cell per-band coordinate guard. Exact CPU/GPU parity
is not claimed outside that shared domain, and the 32-bit lattice hash
period is 2^32 cells. Grain-local chart rebasing remains necessary for
extreme zoom at large UV coordinates.

MacroAppearanceShaders.h transactionally injects the band-limited field
into the existing model fragment shader before tint and PBR lighting. It
adds no textures, Model, mesh, point buffer or render pass. The field uses
the existing transformed UV and authored tile metric, never pixel-seeded
noise, and uses a stable material seed (domain 0) in this first fused path.
Instances of one material intentionally share its UV pattern. New material
detail is revealed as the footprint shrinks; unresolved bands fade smoothly.
No new depth, silhouette or actual point visibility is produced yet.

Renderer3DModels.cpp admits this opt-in path only for the main opaque PBR
pass with a valid normal map, medium/high material quality, no active
vertex deformation, LOD fade, Shader Graph, VT, dynamic GI, environment,
subsurface or mesh material palette. The existing source draw remains
authoritative. The shader/pipeline key has a distinct appearance bit;
optional compile/pipeline failure retries the legacy variant. The shader
consumes one additional U6 block, bound per eligible draw. Existing MRT
surface/specular output injection is applied afterward. No source geometry
or LOD ownership changes, including STRATA's selected ranges.

GpuMaterialState.h includes active appearance parameters in equivalence and
hashing. Disabled materials keep legacy grouping. GPU ICB admission and
live submission revalidation decline appearance materials until their U6
ABI supports it; standard CPU batching and homogeneous instance palette
can share matching appearance state. The new path is a material colour
refinement, not completion of MACRO's meshless microgeometry rendering.
No real-device colour capture, performance or shader parity has run.

Next: renderer-owned visibility/point resolve, GPU point material sampling
with canonical grain-local coordinates, realistic morphology/pigment presets,
normal/height/roughness coupling and temporal/BRDF/coverage acceptance.

## Stage 09: analytical per-fragment granular surface

First depth-writing meshless rendering source, integrated in the existing
Renderer3D opaque model submission. This is a fused point evaluation on
the actual base triangle raster footprint, **not** a new mesh, a complete
point-cloud rasterizer or the tiled compute visibility/resolve path.

For an eligible granular profile, the original visible geometry supplies
material UV, source position and their screen derivatives. The shader
validates a locally orthogonal, metrically calibrated chart. It hashes
the canonical material lattice (no screen/pixel/triangle/draw seed) and
intersects the ray toward the camera with the upper portions of up to nine
nearby ellipsoidal grains. Ray work is in cell-local normalized units.
For a hit it selects the closest valid point, shifts the original UV and
world position, rotates the existing mapped normal onto the analytical
normal, and emits projected fragment depth (GLSL gl_FragDepth / MSL
depth(any)). The existing PBR path samples and shades the point, including
the optional Stage 08B procedural colour field. A miss retains base
position, UV, normal and depth. The material lattice seed is stable; it
is a separate canonical UV field from the earlier planar patch oracle.

The initial contract admits only rigid original-node opaque PBR geometry
and locally calibrated orthogonal UVs, no deformed meshes, material palette,
LOD fade, actor reveal, MRT, RT reflection or baked/dynamic GI variants.
Compatible original-node STRATA draws use the same material path, but actual
STRATA parity has not been verified. Standard depth convention only.
The positive relief is capped by half the cell spacing; maximum diameter
must not exceed that spacing. The view direction must have cosine >= 0.6
to the base normal, so the 3x3 neighbourhood remains bounded. A smooth
2-to-8 projected-diameter-pixel ramp attenuates height and grain normals;
the float-coordinate precision guard and all invalid cases preserve
the base. Perspective and orthographic ray direction are supported by the
96-byte extended U6 ABI (Stage 09; extended to 112 bytes in Stage 10). Failed optional depth shader creation falls back
to procedural colour and then to the original PBR pipeline.

No silhouette expansion, negative relief, arbitrary chart seam continuity,
grain rotation/morphology library, per-view supersampled coverage resolve,
shadow/reflection/depth-motion parity, or live normal-to-height bake cache
in this path. One candidate hit per raster fragment at current render
resolution; overdraw can evaluate additional fragments, and writing depth
may prevent early-Z. Not a claim of 4/16 points per pixel or measured GPU
throughput. The Stage 07 tiled compute evaluator remains independent and
its producer/consumer integration is still pending. No new geometry
buffer or persistent point allocation is introduced.

## Stage 10: grain identity, pigment and grain-local appearance

The analytical MACRO3 hit now carries its canonical cell ID, two
grain-centre-relative metric coordinates and a conservative local
footprint derived from the source chart and the actual grain normal.
This is a material-domain sample, not a stored point or a second mesh.
The same grain and same local location have the same procedural colour
under different views, subject to the normal screen-frequency filtering
and floating-point accuracy.

An opt-in `Material::macro.appearance` can set:
```json
{"strength":0.8,"chroma":0.35,"firstScaleMetres":0.00025,
 "minScaleMetres":0.0000001,"persistence":0.9,"maxOctaves":20,
 "grainMix":0.8,"grainTint":0.4}
```
Both new parameters are in [0,1]. grainMix (default 0.65) blends the
ordinary chart field towards the grain field on valid analytical hits;
grainTint (default 0.5) blends the local multiband field towards a
deterministic constant pigment for that grain. Strength remains the
master opt-in (default 0); no hit or a disabled profile preserves the
ordinary chart appearance. At full grainMix and grainTint the procedural
modulation is constant for a particular grain. BaseColor can still vary.
The hash uses the existing material seed and signed lattice coordinates,
never camera/pixel/triangle/draw IDs. Both fields share the existing
linear-albedo reference and use bounded, symmetric colour headroom.

MacroAppearance.h/.cpp provides evaluateGrainAppearance as the CPU
reference. MacroAnalytic.h returns the local hit coordinates/footprint
and extends U6 to 112 bytes (the 48-byte colour-only prefix is unchanged).
MacroAnalyticShaders.h implements the corresponding GLSL/MSL evaluation
before the original PBR shading. It preserves the chart field on misses;
the contribution of the grain field fades with projected grain size.
The additional coherent bands use local metric coordinates and a
footprint widened near glancing grain normals. They are not a magnified
image or a camera-seeded random colour. The existing GPU material
hash/equality includes both authored controls; no new texture or point
storage, render pass or geometry submission is required.

Limitations: the field is still generic synthetic 2D coherent pigment,
not measured mineral spectra or a true 3D microstructure library. The
CPU reference supports double chart coordinates but the live shader
still obtains hit positions from float UVs; grain-local evaluation avoids
large coordinates *after* a hit but does not restore lost input precision.
GPU numerical/visual parity, filtered BRDF/energy, material graph
integration, actual multi-sample coverage/depth resolve and shadow/
reflection/motion parity remain pending. The live path still evaluates
one candidate hit per covered fragment. It is not the independent
Stage 07 compute pipeline and does not establish 4/16 samples per pixel
or measured throughput.

## Owners and milestones

- MACRO: read-only material microgeometry, virtual page selection, render
  representations, quality budgets, procedural variation.
- Renderer3D and existing RHI: submission, GPU resource lifetime, material/depth/
  shadows/lighting/reflection integration; STRATA is reused for mesh detail where valid.
- TerraWeave: canonical terrain and soil; GRANULAR: ECS loose-solid state;
  PHYSIS: authoritative environmental fields; NEREID: water contact and flow;
  SpectraFX: detached dynamic effects. MACRO must never author their state.
- LENS: independent pass/camera plans. PRISMA: final scene effects, not grains.

Stage 2: shared scene/view budgets, GPU packing and deterministic generator,
actual draw path (CPU fallback, Metal and Vulkan first; no pretend draws).
Stage 3: depth-correct analytic surfels, analytic grain intersection, point splats,
material shading, shadows, transition/coverage conservation and anti-aliasing.
Stage 4: surface binding (mesh/terrain/planet), asset persistence and ECS-derived
revision/dirty regions, GRANULAR/TerraWeave/PHYSIS/NEREID/SpectraFX adapters.
Stage 5: Studio, Inspector, MCP, skill and shader graph/material integration,
mobile/web fallback, examples, real device captures and performance evidence.

## Stage 11 — continuous normal-derived relief and stable texture footprints

`MacroReliefRay.h` adds `intersectContinuousRelief(profile, tile, ray, out)`:
the source remains the periodic `NormalHeightTile` baked by the existing normal
integration or explicit-height importer. Input is a canonical double UV, a unit
toward-eye direction in metric U/V/N, a physical sample footprint and a bounded
cell budget. The oracle walks texel-centred bilinear cells and solves the
quadratic height/ray equation in each cell, selecting the largest positive ray
parameter before the camera. It returns periodic hit UV and the geometric normal
derived from the same faded height field, not a second application of normal-map
slope. Macro1, grazing views and unresolved texels retain the base raster;
negative-only relief never removes base coverage. Invalid inputs and budget
exhaustion preserve output and require fallback; at most 4096 cells per call,
64 by default. No allocation, no mesh, no new texture authority.
The reference supports normal, normalHeight and granular substrate relief but
does not combine continuous and grain hits or integrate GPU texture residency.
Bilinear height is continuous at texel seams; its gradient can change there.

The existing GLSL/MSL granular hit permutation now retains pre-hit chart UV
derivatives for the procedural chart field, base colour, team mask, normal,
metallic/roughness, emissive and AO texture lookups. The gradients are widened
by the hit's conservative local footprint rather than derived from unrelated
adjacent grain hits. Misses use the original chart derivatives. Injection is
still all-or-nothing and uses the existing 112-byte U6, texture slots and shader
fallbacks. No change to ordinary non-MACRO materials.

The continuous height oracle is CPU reference only: a runtime baked-height
resource owned by the texture pipeline, GPU ray/coverage integration, signed
recession/silhouette handling, multiple screen samples, STRATA/auxiliary
parity and device verification remain pending.

## Stage 12 — GPU explicit height relief

`normalHeight` materials with Macro2/3 may use a separate analytic depth
permutation (macroAppearance=3). Reuse the existing model-owned height
texture (linear RGBA8 red channel, periodic chart, 2..512 texels per axis,
matching the normal texture, resident full-resolution level zero).
The existing RHI owns its lifetime. Slot tex13 is borrowed only if free;
no additional mesh, allocation, readback or per-frame normal integration.
A missing/unsupported resource, camera/pipeline failure or ineligible
draw retries appearance-only then base PBR. The 112-byte U6 is unchanged,
using grain.w for the maximum signed height in metres.

`MacroReliefShaders.h` traverses at most 64 periodic bilinear texel cells
per covered fragment and chooses the nearest positive root of the local
quadratic before the eye. Traversal exhaustion returns the original
surface. Source chart derivatives, footprint fade and depth tests are
shared in spirit with the CPU reference; float shader precision is more
conservative than the double oracle. Negative relief does not recess base
depth or alter silhouette. Shading uses the authored normal map at the
hit UV, not an extra rotation by the geometric height gradient. PBR map
sampling uses the stable pre-hit derivatives and widened hit footprint.
No grain pigment for the continuous-only permutation.

The renderer admits only rigid opaque metric base-surface main-view draws
on Metal/Vulkan/GL33/GLES3, excluding conflicting slots, reflection
probes, graph/VT/GI/environment and unsupported depth/MRT permutations.
Height texture identity and metric parameters participate in batching;
the unsupported GPU ICB path is excluded. Device compilation and depth
parity remain unverified. Automatic normal-derived GPU bake and
composition with granular hits, multisample resolve, silhouette/auxiliary
passes, STRATA parity and Studio/MCP remain pending.

## Stage 13 — automatic normal-derived relief

For an opted-in `normal` Macro2/3 material, `prepareNormalReliefImage` runs
on an unpublished CPU Model (the glTF importer calls it before upload).
It uses the existing periodic `buildNormalHeightTile` solver, not a second
solver or a GPU readback. The material keeps its authored mode and
`heightTex == -1`; `macroDerivedHeightTex` is a runtime-only Model image
index. No additional mesh, ECS entity or persistent point cloud is created.

The derived chart stores a signed 16-bit code in the RG channels of a
linear RGBA8 image: code 32768 is exactly zero, codes 1 and 65535 are
the negative and positive displacement bounds. Integer level-zero texel
reads avoid byte interpolation before the continuous bilinear ray solve.
The existing 112-byte U6 and tex13 are reused; grain.x is the encoding
flag in this height-only permutation. Explicit normalHeight still uses its
original red UNORM8 encoding. The source normal map supplies shading
at the hit UV once, not a second rotation by the height gradient.

Within a Model, identical normal pixel generation and physical parameters
reuse a derived chart. The immutable source pixel generation is tracked
with weak shared ownership identity, which survives CPU pixel eviction
without retaining the pixel array. The texture cache copies the actual
resident owner's identity into each borrower and promoted image.
Stale source, changed normalScale/metric/displacement, missing resident
texture, unsupported format, or optional upload failure fall back to
ordinary normal/PBR or appearance. Internal images are hidden from
ordinary material and graph binding/name lookup, not promoted as a
second independent texture cache. Per-model limits: 32 derived charts
and 1,048,576 total texels (4 MiB level-zero RGBA8 data), each 2..512
texels per axis.

Current automatic import admission: uncompressed periodic common UV0
normal maps without independent texture transforms, opaque PBR and
Macro2/3. Native callers can use the preparation API before publishing
the model. No automatic rebake for in-place GPU texture edits or
Texture Graph generations, no persistent derived asset/cache sharing
across Models, no granular substrate composition yet. A cache generation
identity mismatch is a conservative miss even if bytes are identical.
The ordinary GPU relief restrictions from Stage 12 still apply.
Isolated GLSL kernel compilation and readback passed in software Mesa
for both desktop and ES profiles; integrated C++/Metal/Vulkan rendering,
performance, coverage/silhouette and actual scene captures remain pending.

## Stage 14 — composite normal substrate and analytical grains

Granular Macro2/3 imports can prepare the same normal-derived RG16 chart
as normal-only materials. No new texture owner, authored height field,
mesh or stored per-grain geometry. The existing texture generation and
physical-parameter provenance checks still apply.

`intersectCompositeRelief` first finds the nearest positive continuous
substrate hit. Each candidate grain uses the signed, footprint-filtered
height at its stable canonical centre. Clip its upper ellipsoid radius
to the remaining `maxDisplacementMetres` above that anchor. Evaluate the material tangent normal at the same jittered site, including
normal scale and RG reconstruction for BC5. The inverse Jacobian of the
calibrated metric UV chart supplies its world axes and mirror parity. Rotate
the seeded grain frame toward that site normal for view and local sunlight
rays. Bound the rotated solid by its original projected disk and displacement
envelope. The closest positive hit of the substrate and grains owns depth.

The swept projected ray interval uses the smaller of the displacement cap
and the sum of the footprint-filtered substrate bound and the visible grain
height. Expanded by half a grain cell it supplies a conservative candidate
rectangle; a fully faded substrate no longer consumes the grain budget. Reject
windows exceeding 64 grain candidates before evaluation. The continuous
height trace retains its separate 64-cell budget. An incomplete substrate
trace returns base coverage; an incomplete grain search retains the
completed substrate. No partial candidate winner escapes. Negative-only
relief does not remove source coverage. Existing small-ellipsoid profile
admission and view-angle/float precision guards remain in effect.

`MacroCompositeShaders.h` adds Renderer3D mode 4 on the existing analytic
PBR shader. The 112-byte U6 is unchanged; shape.w is the total displacement
bound, grain.w the authored grain upper radius. Reuse tex13 for the
resident signed RG16 chart and the stable material-cell seed. Only grain
winners use grain-local pigment and transfer the difference between the
fragment normal and the site normal to the geometric hit normal. Substrate
winners preserve their ordinary normal-map evaluation. One depth output and source-gradient PBR sampling are retained.

Granular Macro2 or profiles outside analytic grain admission can use
height-only mode 3. Missing/stale normal-derived resources retain the
previous grain-only/appearance/base routing. Optional depth pipeline
failure retries appearance then ordinary PBR. One hit per covered fragment;
no silhouette, signed recession, multi-sample resolve, device acceptance
or verified STRATA/auxiliary-pass parity yet.

## Stage 15A — exact screen-sample coverage resolve

The existing ScreenGrid remains the sample-address authority. Only stride=1
grids supply exact pixel groups (1, 4 or 16 samples). Use screenPixelSampleId
to gather the row-major grid into complete pixel-major batches. A coarse
Macro1 grid never invents independent visibility at neighbouring pixels.

MacroScreenResolve.h defines ScreenResolveSample (80 bytes), with base and
candidate scene-linear shaded colour/depth, view-local surface owner tokens,
separately stamped global sample IDs, source eligibility and readiness.
The host must produce the base sample even for background and non-MACRO
occluders, and must prove that a candidate was evaluated on the same ray.
Use resolveScreenPixelAt to validate the actual grid site. A bad base record
invalidates the entire group; a stale, ineligible, wrong-site or farther
candidate retains that lane's base. The 48-byte ScreenResolvedPixel retains
coverage and selection masks, colour average and selected depth range.
The original input plus selectedMask recovers exact per-sample depths.
UniformDepth and UniformOwner are independent diagnostics, not authority to
write a single-sample depth attachment. Never average mixed depths.

GpuScreenEvaluator owns an optional second compute pipeline via initResolve,
sharing its existing device-generation lease and view budget. dispatchResolve
validates complete groups, borrowed buffer capacities and submission fence,
charges actual sample counts and publishes only successfully encoded batches.
The 16-byte GpuScreenResolveParams includes viewport width to check the exact
sample ID on Metal/Vulkan, including UINT32_MAX at 16384x16384 with 4x4
sampling. Invalid pixel output has zero completion flags. Input and output
storage remain host-owned and GPU-fenced. No readback in production.
The input records must belong to the same current view/frame generation;
surface tokens must not alias unrelated surfaces.

This stage implements and tests an isolated resolve consumer, not a live
Renderer3D visibility producer, multisampled render target or final scene
colour/depth composite. Do not feed normal-displaced GpuScreenPoint centres
as if they were proven same-ray hits. Temporal history, occluder coverage,
STRATA parity and actual render-target integration remain open.

## Stage 15B — first whole-view raster sampling baseline

The existing PRISMA render-size negotiation can now opt into integer 2x
or 4x internal extent, equivalent to 4 or 16 independent raster sites
per output pixel. Native callers use Prisma::setMacroRasterSampling(rate,
sampleBudget); zero selects AIVERSE_MACRO_SSAA=2 or 4, one explicitly
disables. Existing clients that call renderSizeForOutput before beginScene
use the larger size with the SAME Renderer3D, base geometry and analytic
MACRO PBR shader, not a second geometry renderer. Ordinary opaque objects
also rasterize and depth-test at each site. This is intentionally a
whole-view reference/fallback route, not a local tile optimization.

MacroRasterSampling.h caps the requested internal extent at 8192 per
axis and 16,777,216 raster sites. If the requested rate exceeds the budget,
try the next lower integer rate (4 -> 2 -> 1). Do not cap the ordinary
native viewport on fallback. A 1280x720 output can use 4x; 1920x1080 at
the default budget can use 2x; 3840x2160 stays native. This is a sample
budget, not a guarantee of total frame VRAM or frame time.

Prisma preflights its existing size-owned scene HDR colour/depth,
output-size HDR scratch colour/depth and box shader before returning a
larger extent. The request belongs to the current sequential view and is
consumed by resolve. HDR/High, Metal/Vulkan/GL33, and compatible display
effects only; active temporal resolve/upscalers, depth-based effects,
authored compositor, sky/fog/underwater prevent admission. The existing
PrismaScreenLighting wrapper suppresses its legacy temporal history only
for admitted raster sampling; it does not add another history.

After scene rendering, the exact box shader reads all 4/16 source HDR
texels by integer coordinates before the existing display composite.
The colour pass is owned by PRISMA and uses its existing target retirement
mechanism. The full-resolution source depth remains intact for all scene
depth tests; no mixed depth average, fabricated owner IDs or output
depth replacement. Stats report macroRasterSamplesPerAxis,
macroRasterBudgetLimited and macroRasterResolved (encoded, not GPU
completion). Native device/scene acceptance is not yet demonstrated.

This path does not feed Stage 15A's stamped SSBO resolve, does not yet
produce local transient tiles, and does not establish explicit STRATA
microgeometry parity or temporal flicker elimination. The next local
producer must preserve exact frontmost sample identities and use the
existing tile resolve without forcing whole-view supersampling.

## Stage 15C1 — sparse local screen tiles

MacroScreenTiles.h schedules host-supplied potentially visible tile demands.
The fixed 32x32 pixel lattice is aligned to the native output viewport; edge
tiles are clipped. At most 65536 demands and 2048 selected jobs, bounded
sample budget, no full-frame scan or point allocation. Duplicate demands
merge max priority and rate; sort by descending priority then tile ID.
Choose 4x4 or 2x2 samples per pixel for the whole tile, downgrade to 2x2
if needed, otherwise retain native rendering. A demand is not visibility
proof; the existing renderer must still provide exact frontmost samples.

Use makeTileScreenGrid to construct an O(1) full-viewport logical descriptor
for the tile rate (not full-resolution storage). screenTilePixelId and
screenTileSampleId map local tile row/lane to the exact global pixel/sample.
Every record belongs to the current view/frame and matching rate; global
sample IDs from different rates must not be interchanged. Use
resolveScreenTilePixelAt as the CPU reference.

GpuScreenEvaluator::dispatchResolveTile uses the SAME resolve pipeline,
borrowed buffers, device-generation lease and shared per-view budget as
dispatchResolve. GpuScreenResolveParams grows to 32 bytes: rowPixels=0 for
the existing contiguous range; positive for a clipped tile row width,
plus viewportHeight and reserved zeros. Metal/Vulkan compute calculate the
actual global pixel from local row and column, then perform the existing
site/owner/eligibility/depth validation. Each complete 32x32 tile has at
most 16384 input records (80 bytes each) and 1024 output records (48 bytes
each). Keep the original samples and mask for exact selected depths; no
scalar mixed-depth write. Submission metadata includes rowPixels and
viewportWidth. All input/output storage remains host-owned to its fence.

The planner and tile resolve consumer are implemented. They are NOT yet
connected to a live Renderer3D/STRATA tile demand or exact-visibility
producer. No live local colour composite, GPU timing or native parity
claim. Stage 15B whole-view raster baseline remains separately available.

## Stage 15C2a — renderer-owned conservative tile demand

Renderer3D now collects demand from the existing main opaque model submission
path, after the actual MACRO depth permutation is selected and the indexed draw
is encoded. Enable once per beginScene with beginMacroTileDemandCollection,
or use AIVERSE_MACRO_TILE_DEMANDS=1 for the existing hosts. Default off.
Collect direct/instanced, CPU indirect, accepted STRATA GPU-indexed and
GPU-indirect draws. Do not collect shader warmups, colour-only fallback,
shadow/auxiliary passes or later forward SSR replays. A GPU indirect command
may still emit zero triangles; its source bound is a conservative demand.
No GPU completion or frontmost coverage is inferred from draw submission.

MacroScreenDemand.h projects the selected primitive AABB conservatively in
homogeneous clip space, using the existing current view transform and depth
convention. Reject only a common outside plane; an eye-plane crossing uses
the full viewport. Clip and pad the projected rectangle by one native pixel.
The sparse collector merges max priority/rate by stable tile ID; material
tier supplies priority and requested 2x/4x rate. It does not measure screen
footprint, geometry occlusion or actual grain coverage. Bound to 65536
projected regions, 65536 unique tiles and 262144 visited tiles per scene.
If truncated, leave unplanned areas at base. Admission under truncation
can depend on encoded draw order. Clear on beginScene and scene discard.
After the opaque pass planMacroTiles uses the existing sparse scheduler;
macroTileDemandStats reports projection and truncation counts.

makeScreenTileRasterView provides a local raster extent and homogeneous
clip-space crop (scale/bias applied after the original vertex projection).
tileRasterClip preserves clip z/w and the original camera ray, within
float precision. The crop is a producer contract, not yet a live tile
replay shader. A local pass must retain original geometry/LOD selection
and rasterize all relevant occluders, not only MACRO items. Use native-size
views for demand collection; do not combine this diagnostic with Stage 15B
whole-view supersampling. No scene colour/depth changes, separate camera,
full-frame point cloud or additional geometry owner.

## Stage 15C2b — exact raster tile attachment gather

Use the Stage 15C2a homogeneous crop and native raster coverage to produce
two matching colour/metadata capture pairs at tile.width*rate by
tile.height*rate. These are borrowed from the scene renderer, not owned
by MACRO. MacroTileCapture.h defines the interchange and CPU reference.
Colour is scene-linear RGBA16F or RGBA32F. Metadata is RGBA32F with exact
device depth01, low16/high16 halves of a nonzero view-local 32-bit surface
owner, and state. Base state 0=missing, 1=known ordinary/background,
2=known MACRO eligible. Background owner zero is valid only at depth 1
with state 1. Candidate state 0=missing, 1=known. No blend, sRGB, filtered
owner reads or aliasing unrelated surfaces. All ordinary occluders must
write their own base visibility, and a candidate producer must prove
same-ray coverage before publishing. The host clears/reinitializes each
metadata image before capture.

TileCaptureKey carries actual submission fence, nonzero unique per-view
render epoch, full viewport extent, tile ID and rate. Both captures
must have that current identity and explicitly matching texel row
orientation. The renderer is responsible for matching generation,
projection, depth convention and single-sample mip0 2D textures;
RHI textureInfo verifies dimensions and format, not texture provenance
or subresource sample counts. Host retains borrowed images and buffers
through GPU completion or proven queue-ordered reuse.

GpuScreenEvaluator::initTileCapture/dispatchTileCapture gather integer
texels into pixel-major ScreenResolveSample records using existing
global sample addressing. The 32-byte GpuTileCaptureParams and
Metal/Vulkan TextureResources compute pipeline are optional under the
same lease. Invalid base records remain unready (the entire pixel must
fall back); invalid candidates leave the exact base sample. The existing
resolve compares owner, eligibility and depth. dispatchCapturedTileResolve
checks capture key, count and current GPU fence before the rectangular
resolve. Capture and resolve each charge the shared sample and dispatch
budget; plan for two operations per admitted tile. No production CPU
readback or extra texture owner; no mixed scalar depth publication.

This is the GPU bridge for actual local raster attachments, tested on
uploaded fixture textures. It does NOT create those attachments,
replay the renderer's scene, evaluate the tile's MACRO rays or composite
the resolved result into the live frame. Live frontmost visibility,
actual scene/STRATA parity and integration remain open.

### Stage 15C3a — conservative native HDR composition boundary

`GpuScreenEvaluator::dispatchCapturedTileResolve` now carries the exact
capture key and source buffer through to the resolve submission.
`initTileComposition` and `dispatchTileComposition` provide an optional
Metal/Vulkan in-place storage RGBA16F colour update. Native centre metadata
must be the actual frontmost centre-ray RGBA32F attachment in the same
owner namespace; both native images share a physical row orientation.
Only complete, fully covered, single-owner pixels with an accepted MACRO
lane and matching eligible native centre owner are stored. Missing,
mixed-owner, edge, stale, malformed or ordinary centre-ray cases preserve
native colour. Scene depth is read-only and no approximate depth is written.

Register `Renderer3D::setMacroOpaqueTilePass(tileSampleBudget,maxJobs,fn)`
after beginScene. The callback receives current view epoch, real submission
fence, actual projection, scene targets and tile plan after final opaque
draws (including mirrors), before transparency. It must close all its own
encoders and keep resources alive through actual completion. The native
pass resumes with colour and depth loaded. PRISMA optionally upgrades its
existing size-owned HDR target with storage usage, preserving ordinary HDR
on failure; the screen-lighting and LumaWeave wrappers forward the request.
The hook is inert without registration, disabled for whole-view MACRO SSAA,
LDR and diagnostic colour paths. Charge gather and resolve per subsite,
composition per native pixel, all against one shared budget.

This is the checked composition endpoint and scheduling boundary, not the
actual renderer raster producer. Do not register an approximate visibility
producer: it must replay the original selected LODs, all opaque occluders,
native centre provenance, and same-ray base/candidate colour. Mixed-owner
edge composition and per-sample depth, SSR/GI/temporal consistency and
real-scene GPU acceptance remain separate gates.

### Stage 15C3b — cropped native-centre raster producer

`MacroTileReplay.h` adds `replayMacroTile`, a bounded renderer-side
producer of three real render-target passes: native centre at clipped
native tile size (one metadata output and scratch depth); base at 2x/4x
(two MRT outputs and scratch depth); candidate at the same sample rate
and projection (two MRT outputs and cleared scratch depth). The actual
draw callback binds its compatible shaders and replays the original
selected geometry and all ordinary occluders with stable surface-owner
tokens. Native/base clear metadata explicitly represents background;
candidate clear means missing, not a hit. It then encodes capture,
checked resolve and guarded HDR composition. A failed/incomplete replay
does not encode composition. No pass opens on invalid keys, aliasing,
incompatible extents or insufficient shared budgets.

The native centre metadata may now be tile-local RGBA32F: at most
32 x 32 texels (16 KiB logical colour storage), including clipped edges.
Its row orientation is explicit and independent of the full scene;
legacy full-view centre metadata remains supported with the scene row
orientation. The producer uses the existing tile crop at rate 1 for
the native centre, not one of the rate-2/4 subsamples. The scene colour
is borrowed and scene depth is read-only. Scratch resources and the
evaluator remain host-owned; reuse only after real completion or proven
ordered reuse, including on partial failure. Raster sites and passes
are separately bounded from the capture/resolve/composite compute
budget. These limits are not measurements of GPU time or triangle cost.

The generic replay endpoint now creates real MRT passes, but the
production Renderer3D selected-command replay and its PBR metadata
permutations are **not yet attached**. No automatically enabled
scene producer, mixed-owner edge or silhouette change, depth replacement,
STRATA parity or temporal performance claim. Do not supply approximate
geometry or omit an occluder to enable this path. See Stage 15C3b handoff.

### Stage 15C3c1 — exact selected opaque geometry replay

Renderer3D now arms a bounded `SelectedOpaqueCommands` inventory only
for a registered MACRO callback with the actual negotiated HDR target.
The ledger captures the encoded main-opaque mesh/model commands, including
ordinary occluders, direct and instanced members, the original CPU MDI
command ranges and firstInstance, GPU-authored single arguments and STRATA
packet buffers/count/stride. GPU ICB records its group token and member
identity but is not yet a replayable material path. A source slot is a
frame-local renderer item, not a draw ordinal; repeated CPU cluster ranges
retain the same owner. Model and mesh owner namespaces are disjoint.

The existing opaque boundary seals the ledger and passes the borrowed
command span plus actual scene-linear clear colour to the callback.
Custom opaque callbacks, mirror surfaces, legacy outlines, SSR scene
capture, surface MRT, invalid records or ledger truncation conservatively
suppress the callback rather than publishing an incomplete scene. This
does not change native rendering. The source ledger resets every view.

`replaySelectedMacroTile` performs the three existing local raster passes
using `replaySelectedOpaqueCommands`: a compatible material binder
provides per-source state and phase-specific shaders, and the helper
issues the actual indexed RHI calls without reselecting LOD. CPU
instanced/MDI members are replayed individually with their own uniform
state, preserving exact index/baseVertex addressing. GPU-selected packets
are reused as borrowed GPU arguments, never read back or reconstructed.
Unsupported ICB, missing GPU capabilities, invalid buffer ranges and
insufficient geometry budget fail preflight. Charge worst-case indirect
command count independently of raster sites and compute; all three
phases must fit before opening scratch passes.

This is geometry submission infrastructure, not an automatically enabled
production PBR/provenance binder. Actual phase shader permutations,
renderer-owned scratch allocation and retirement, and support for
custom occluders/ICB remain pending. A compatible binder must preserve
the complete selected material/deformation/alpha state; no scene parity
is claimed from the CPU recording test.

### Stage 15C3c2 — opt-in renderer-owned local PBR path

`Renderer3D::enableMacroLocalTiles(sampleBudget,maxJobs)` registers the
existing opaque callback for one view; call after beginScene. The
experimental environment flag `AIVERSE_MACRO_LOCAL_TILES=1` registers it
automatically before render when PRISMA is active. The renderer must
have a live RenderDeviceLifetime lease. Default rendering stays unchanged.

`MacroTileModelShaders.h` adds separate native-centre, base and candidate
model shader permutations, cached by phase and original MACRO mode.
U7 contains the vertex clip crop, original physical screen-site mapping
and exact owner words. Original full-view projection and shading inputs
remain intact. Native uses the recorded main-pass MACRO mode and outputs
metadata; base disables analytical depth while retaining eligible chart
appearance; candidate uses the recorded analytical mode and publishes
ready only on a complete hit. Non-MACRO candidate draws still participate
in depth tests but are not selected. Unsupported shader/state combinations
fail the scratch tile, never fall back to incomplete raster coverage.

The first automatic binder supports compatible built-in rigid model
materials, direct/instanced source members, CPU MDI, GPU single indirect
and STRATA packets. It reuses existing material/uniform binding and
requires checked graphics pipeline and indexed encode status. New
Metal/Vulkan RHI paths accept single-sample homogeneous RGBA32F scratch
attachments; Metal's mixed-MRT policy is not relaxed. Vulkan validates
the narrowly allowed RGBA16F render+storage target usage. All scratch
colour and metadata are FP32; the existing PRISMA scene is FP16.

The renderer-owned `TileScratchPool` has eight slots, each with seven
local textures and two record buffers; a maximum-size slot needs about
2.38 MiB logical storage, eight about 19.03 MiB, excluding driver padding
and depth-format differences. Every acquisition, including partial
allocation or encoding failure, is retained until its real completion
fence; no same-submission scratch reuse or runtime waits. Exhausted slots
or budgets retain the native pixel path. Resident-memory accounting
includes scratch handles. Shutdown requires confirmed GPU idle.

This is an experimental, source-integrated path, not acceptance on real
Metal/Vulkan. Ordinary Mesh/TerraWeave custom opaque, ICB, palette,
deformed/graph/VT/GI/SSR/MRT or other incompatible scenes must still
retain their native frame. The native-centre provenance is a same-view
replay, not an independently proven equality check against the actual
native depth attachment. Mixed-owner edges, silhouette expansion,
temporal stability, broad scene support and real-device validation are
remaining work. Inspect `macroLocalTileStats()` and
`macroOpaqueReplayBlockers()`; encoded means CPU-side submission, not
actual completed or visible output.

### Stage 15C3c3 — mixed Mesh/model occlusion and native depth gate

The experimental automatic local tile path now also accepts ordinary
opaque Renderer3D Mesh draws alongside the compatible model/PBR path.
`MacroTileMeshShaders.h` adds native, base and candidate permutations of
the existing lit Mesh shader, with the original vertex/index layout,
fixed-function depth, lighting, tint and geometry. Only clip xy is
cropped; the original camera projection stays in U1. Native/base
publish a non-MACRO owner (state 1); candidate writes depth and missing
state (0) so a Mesh can occlude the microgeometry but never become a
MACRO candidate. Ordinary Mesh shading is not a new authored MACRO
material route. The renderer shares `bindMeshDrawState` with the native
pass rather than maintaining a second uniform packing path. Three
optional FP32 scratch pipelines are initialized lazily and retired at
the renderer's confirmed-idle shutdown. Water-flow/marked water and
unrepresented custom opaque geometry remain explicit fallbacks.

`GpuNativeTileTarget::sceneDepth` is now mandatory. Composition samples
the actual original full-view depth attachment at the destination
pixel, not the scratch tile depth. Replay native-centre depth must
match within four adjacent float32 representable values (signed zero
canonicalized; nonfinite/out-of-range and clear depth 1 are rejected).
This is an additional conservative guard alongside the existing owner,
sample-site and coverage admission; it is not a proof of ownership for
coplanar draws. No depth write or CPU readback is introduced. On
mismatch the GPU leaves the native HDR pixel untouched. The borrowed
native scene depth shares the physical orientation of the scene colour;
cropped metadata keeps its independently declared orientation.

TerraWeave/heightfield terrain still enters through a custom opaque
callback. Its existing immutable selected LOD/morph/texture snapshot
is the next integration point: provide a genre-neutral exact replay
contract and compatible metadata shaders, not a second terrain LOD
selector or an approximate depth proxy. MACRO material authoring for
terrain, arbitrary custom passes and GPU ICB remain pending. Full
engine shader/RHI compilation and hardware visual acceptance have not
been performed at this stage.

### Stage 15C3d — ordinary GPU ICB sources and deterministic focus

TerraWeave integration is delegated to the separate terrain agent; this
stage does not change terrain files or enable an approximate custom
opaque replay. The remaining MACRO work proceeds independently.

Ordinary homogeneous Metal GPU ICB groups can now retain their actual
GPU-authored source argument buffer and source-slot offset in the
selected command inventory. The original ICB token remains provenance;
never execute that token against a different tile PSO. Before authorizing
source replay, verify the original ordinary material equivalence, no
per-command PBR/VT, no graph, no alpha coverage, no MACRO fused
material, current submission and valid GPU source slot. Validate all
possible authored near/far command ranges, single instance, zero
firstInstance and a valid base vertex. Then use the original GPU
generated argument via drawIndexedGpuIndirect in the scratch pass:
no CPU readback, repeat LOD decision or geometry reconstruction.
Token-only, incompatible, invalid or unsupported ICB retains the
native frame. Actual hardware ICB/PBR parity remains unverified.

ScreenTileOrder::CentreFirst preserves the original descending material
priority and chooses equal-priority tiles by exact integer squared
distance from the viewport centre (including clipped edge tiles), then
tile ID. The automatic local path uses this policy, while existing
explicit callbacks and diagnostic planners default to Scanline.
This avoids scanline starvation of the central close-up area and
is deterministic for identical demand sets regardless of insertion
order. It does not provide temporal reprojection, remove every possible
budget-induced transition, increase the scratch slot cap or claim
full-screen MACRO coverage. Actual motion/zoom image acceptance and
scratch throughput remain subsequent gates.

### Stage 15D1 — temporal scheduling and bounded submission pressure

The automatic local tile path now borrows a sparse CPU scheduling history
from the current PRISMA view. Explicit third-party callbacks remain
stateless by default. PRISMA owns up to 16 independent view histories,
forwards them through the existing post wrappers and erases them on
camera cuts, global motion/profile reset, view retirement and shutdown.
A changed size, missing/repeated frame serial or unfinished transaction
drops the previous preference set. Only successfully encoded tiles
enter the next preference set; planned/failed tiles do not. This is
CPU submission history, not GPU completion, visibility or colour history.

Current material priority remains the primary ordering. At equal tier,
previously encoded tiles receive a bounded squared-distance preference
(4096 in doubled native-pixel coordinates) before the existing tile-ID
tie break. A tile that dropped to 2x2 retains that rate until it has two
consecutive encoded low-rate frames; then it may promote to a requested
4x4 if the current budget permits. Disappeared demands are never replayed
from history; all owner, depth and coverage guards remain per-frame.
No temporal reuse of colour, depth, resource handles or geometry.

The eight-slot scratch pool still requires actual completion fences
before reuse. The automatic route now admits at most two scratch
acquisitions per renderer per GPU submission, shared by its views, and
never more than currently free/completed slots. This conservative policy
reserves capacity for existing Metal (three in-flight frames) and Vulkan
(two) without extending memory or waiting for the GPU. It trades
coverage for steadier submissions: at most two 32x32 native tiles per
submission, not full-screen detail. Explicit external replay remains
under its original budget and fence contract. Multi-view fairness,
higher throughput and GPU timing-based adaptation are pending.
Inspect retainedTiles, deferredPromotions and submissionJobLimit in
the existing per-view local tile statistics.

This stage reduces scheduling churn; it is not temporal reprojection,
a guarantee against visible seams/flicker, or real motion/zoom image
acceptance. Native shader/RHI/full engine validation remains pending.
TerraWeave integration remains delegated.

### Stage 15D2 — spatial feathering of local tile boundaries

The automatic local tile route fades its refinement contribution to
zero on each internal tile border, with a four-native-pixel
smoothstep ramp. A true viewport edge does not fade. Clipped tiles
remain bounded; a one-pixel internal edge may deliberately retain
only the native colour. Radius 0 preserves the original exact
composition contract; explicit callers may opt into radius 1..8.

The feather compute pass reads the CURRENT native HDR colour as a
sampled texture before the storage-image composition pass. It copies
raw resolved records into a distinct local buffer, blends the two
scene-linear colours where appropriate, and suppresses composition at
zero weight or invalid border colour. All existing owner, sample-site,
coverage and actual native-depth guards still apply to the final write.
No previous-frame colour, same-dispatch read/write alias, raw-resolve
mutation, extra mesh, or depth write. Feathering is a separate fourth
compute dispatch (one extra native pixel visit); there are still three
raster passes. Failed feather encoding prevents composition.

The fence-owned scratch pool allocates one additional 48-byte record
per native pixel, at most 48 KiB per slot and 384 KiB for eight slots.
All three buffers must be distinct and survive the real GPU fence,
including partial failures. The conservative two-tile automatic
submission cap is unchanged.

This is spatial blending, not temporal image accumulation. Even
adjacent refined tiles fade along their shared internal border;
image-quality testing may justify a more selective transition policy.
Actual motion/zoom image acceptance, broader scene compatibility,
adaptive throughput and full Metal/Vulkan RHI validation remain
pending. TerraWeave remains delegated.

### Stage 16A — shared MACRO material authoring and Studio controls

The project material library accepts the version-1 `aiverseMacro` block
through existing `material_set`, `material_apply` and the genre-neutral
`AppearanceAuthoringService`. This is the same physical profile as imported
glTF extras, except that authored heightTexture is a project-relative image
path, not a glTF textureInfo or runtime image index. Missing block retains
the existing material; explicit off disables MACRO. Validate unknown fields,
version, metric repeat, coupled grain diameters/scales and uint64 seed before
resolving height data through the existing asset loader. Dormant off settings
are validated too. A successful override invalidates the previously derived
height binding. There is no runtime readback or automatic GPU-resident normal
rebake in this adapter.

Studio's existing Materials inspector has a collapsible MACRO group with
20 typed fields, including modes off/normal/normalHeight/granular,
maximum MACRO1–3, physical dimensions, height image, grain and procedural
appearance. Mode-dependent controls reuse the existing PropertyField and
asset picker. Apply & save submits one flat typed patch through the existing
studio.materialPatch bridge; native code merges the nearest resolved profile,
validates the final block and saves through material_set. It resolves a newly
selected height image from an asset GUID, not an arbitrary browser path.
Seeds are transported to the browser as decimal strings to preserve uint64.
The inherited block is replaced as a whole; no nested inheritance ambiguity.
The feature remains opt-in; settings do not prove a supported raster path.

Full Studio compilation, GPU material preview, normal-derived relief for
already-uploaded library material overrides, source/format admission, asset
dependency lifecycle and native visual acceptance remain separate gates.
TerraWeave integration remains delegated. See the Stage 16A handoff for
isolated checks and exact source commits.

### Stage 16B — material preview and height-map asset lifecycle

The Stage 16A authoring block is now connected to the native material
preview. In Materials > Properties > MACRO, edit the existing material
draft and Apply & save, then open Preview material. Normal/height
references resolve through the ordinary project asset loader. The
enabled MACRO preview uses a calibrated planar PBR sample, rather than
the ordinary sphere's distorted UV chart. Its physical X/-Z axes map
one UV repeat to the exact authored metres; the preview uses canonical
transformed UV and does not apply the original mesh's UV transform
again. Only the original two-triangle sample is created. The existing
normal integration runs before GPU upload on that unpublished preview
model. Explicit height is checked against the normal chart. Supported
local HDR preview uses its own PRISMA post owner and the existing
Renderer3D opt-in; actual local tile encoding is not guaranteed.

The preview camera allows a distance down to 10 micrometres with a
preview-specific near-plane policy. This is a camera control limit,
not a demonstrated rendering resolution or visual acceptance. Returning
to ordinary material preview reconstructs the original sphere.
Preview failures retain diagnostics/native fallback as appropriate;
the scene's camera settings and terrain implementation are unchanged.

Height-map references (including dormant disabled profiles) participate
in existing material dependency discovery and legacy/indexed material
asset path repair. The dependency graph exposes the height input.
A mode switch away from normalHeight removes a hidden pending height
draft; native validation rejects incompatible explicitly submitted
bindings. Library inheritance follows the existing base chain. Native
material patches admit up to 64 existing typed fields, including all
20 MACRO fields in a single transaction. Seed is kept lossless.

A compatible existing imported derived height index may survive a
nonphysical profile edit; renderer generation/metric/normalScale
validation remains mandatory before use. Explicit invalid library
profiles disable MACRO rather than retaining stale active settings.

### Stage 16B2 — resident authored normal relief

A library layer that explicitly supplies both a compatible MACRO
normal/granular profile and normalMap can prepare derived relief during
appearance asset publication even after the base Model has uploaded.
The shared MacroResidentNormalBake adapter requires the original full-size
periodic uncompressed linear RGBA8 upload and its exact retained decoded
pixel generation. Check native texture metadata; reject unleased borrowed,
procedural, VT, compressed or HDR sources. Never reread a filename to
guess which pixels are currently on the GPU. Upload provenance is now
certified only by the actual uncompressed full-size RGBA8 upload path.

Reuse the exact existing or pending chart for the same source generation,
normal scale and physical metric, even when the CPU bytes have since
expired. Otherwise solve with the existing normal-to-height integrator
and encode the same signed RG16-in-RGBA8 format. Keep the existing
32-image / 1 Mi-texel per-Model cap across resident and pending charts.

The existing ModelImageUploadTransaction owns the exclusive derived
image, reserves its internal slot, and keeps abort/commit lifetime
semantics. No file-cache identity, GPU readback, draw-time solve, or
immediate destruction of published images. A healthy-device optional
allocation failure or evicted source generation retains native fallback.
The GameView appearance boundary invokes this genre-neutral adapter;
ordinary non-MACRO texture loading is unchanged. For new eligible normal
sources it uses the existing bounded CPU decode cache, not unbounded
per-material pixel retention. Later separate layer edits and other hosts
without this preparation hook may still fall back. The renderer must
recheck generation, dimensions, format and metric before using the chart,
including after shared-cache promotion.

Studio preview and runtime source integration are not full Studio/engine
build, real Metal/Vulkan visual validation or release readiness.
TerraWeave remains delegated.

### Stage 17A — coverage-first local replay admission

Automatic local HDR tile replay chooses complete 2x2 tiles by current
material priority, retained centre rank and stable ID, then spends any
remaining sample budget on 4x4 promotions in that same order. Historical
promotion delays still apply. Explicit callbacks and the public sparse
planner default to QualityFirst (the original requested-rate greedy
algorithm). Clip-edge tiles charge their actual pixel count. Ranking
keys are cached once per unique demand, not recomputed inside sort.

Before closing the main opaque encoder, cap automatic jobs by both real
completed/free scratch availability and the worst-case exact selected
opaque command count for all three raster passes. If no complete replay
fits, preserve the native pass and colour. Keep the existing independent
raster, compute, draw, fence and native-depth guards at execution. No
visibility inference from AABBs and no skipping individual occluders.

Renderer diagnostics expose unique demands, skipped and downgraded tiles,
scratch submission limit, replay job limit, draw-limited jobs, estimated
draws per pass, planned/encoded samples and native pixel footprints.
Encoded work is not proof of GPU completion or refined-pixel coverage.
No GPU timing-driven feedback, larger scratch throughput, or default
enablement is claimed. Terrain remains delegated.

### Stage 17B1 — completed-view GPU pressure governor and scratch burst

The existing PRISMA per-view scoped GPU timing owner drives the optional
automatic MACRO replay work governor. It consumes only a fresh completed
view query sequence, with the completed-fence snapshot at read and
bounded freshness (eight CPU frames / completed fences). This is
whole-view pressure, not isolated MACRO GPU time. No nested scope, timing
queue drain, whole-frame substitution, FPS or CPU-frame-time estimate.
A new view baselines the existing query; camera cuts, retirement and
device shutdown use the existing bounded history owner.

The default 60 Hz target has four work tiers: Low (one 2x2-budget
tile), Medium (one 4x4-budget tile), Balanced (two 4x4-budget tiles),
Burst (three 4x4-budget tiles). Four consecutive slow queries above
115% of target step down; 24 fast queries below 75% step up, with six
new-query cooldown after a step. Repeated CPU visits and duplicate
sequences never advance streaks. Missing/stale timing removes burst
permission and keeps previous reductions; an untimed new view keeps
the conservative two-job baseline. Caller caps, exact draw cost and
coverage-first planning still apply.

The eight-slot scratch pool and actual completion-fence lifetime remain
unchanged. A third automatic job is admitted only if the available
free/completed slots can retain two additional slots; the stable two
jobs remain available under the original policy. All views using this
renderer share occupied slots in the same submission, including failed
allocations. No guaranteed multi-view fairness or cross-renderer cap.
The extra third job does not require more persistent slots or same-fence
aliasing. Renderer diagnostics expose the tier, view timing freshness,
sequence, measured view ms and adaptive sample budget. Live native
throughput, host timing coverage and actual GPU performance remain
unverified. TerraWeave remains delegated.

### Stage 17B2 — rotating view admission and scratch reuse

The renderer keeps a bounded 32-participant CPU roster of eligible
automatic MACRO requests from the preceding consecutive GPU submission.
Use the presentation history's process-unique generation identity (not
a camera ID alone, pointer, or GPU handle). A camera with no available
scratch still records demand if it passes the selected-command/binder
preflight. With multiple previous contenders, reserve the available
stable jobs one per camera in rotating identity order. Render order
cannot steal another camera's reservation. New cameras join the next
submission; a missing camera can leave one submission's reservation
unused. A single contender or new roster keeps the existing up-to-three
burst policy. No roster survives a submission gap; duplicate visits do
not receive more jobs. Stateless hosts share one anonymous participant.
This is bounded best-effort scratch fairness for ONE Renderer3D, not
equal GPU time, a global multi-renderer scheduler, or guaranteed
utilization under changing views, late GPU fences or allocation failures.

Scratch slots remain exclusively owned until real GPU completion.
Prefer exact ready shape, then exact partial retry, then unused slots;
when full, prefer completed slots with compatible attachment groups.
On retarget, reuse exact-format/extent native and sample textures
independently; reuse storage buffers whose native logical capacity is
large enough, otherwise allocate a replacement before releasing the
completed old buffer. A smaller tile dispatch never consumes stale
tail records. Never reuse within the same fence, including a failed
partial attempt. Eight slots and exact attachment size checks remain;
buffer high-water capacities are bounded by the maximum tile shape.
Renderer diagnostics expose previous contenders, grant/deferral,
duplicate/full registry and scratch reuse/create/release/failure
counters. These are CPU/encoded-work metrics, not GPU timing evidence.

### Stage 18A — focused native acceptance and evidence

Run `python3 tools/macro/acceptance.py` from the clean feature checkout on
macOS with BUILD_VOLUME mounted (or pass an absolute external build path).
Use `--backend metal|vulkan|cpu`, `--jobs 4`, `--no-studio` for focused
backend-only runs. The default macOS run includes Studio. Vulkan mode
requires the Vulkan RHI; CPU mode is explicitly not native GPU acceptance.
Studio fixtures in this runner require macOS. The runner compiles the
portable core, actual runtime/appearance host, MCP and requested native
GPU/Studio targets; builds and tests have separate results. Every run
creates unique revision-stamped logs/JUnit/report.json on the build disk.
A failed compile cannot launch stale binaries for its suite. Require the
exact expected test list; SKIP, missing, duplicate or incomplete native
evidence fail the focused run even when CTest exits zero. Full native
compute fixture requires storage RGBA16F and all 16 capture/composition
cases, including four spatial-feather cases; no optional HDR skip can be
reported as native full-fixture PASS. CTEST_FULL_OUTPUT preserves all
per-case evidence. Vulkan backend execution alone does not establish
physical (rather than software) GPU execution.

This is still an uploaded-attachment GPU fixture, not actual selected
geometry PBR raster replay. The report always sets release_ready=false
until independent production render/visual, measured timing/stability,
platform and feature merge gates are completed. Do not merge on a
focused runner PASS alone. TerraWeave remains delegated.

### Stage 18B1 — production Renderer3D Metal scene fixture

`macro_renderer_metal` is separate from the uploaded-attachment
`macro_gpu_screen_metal` compute fixture. It uses the actual renderer,
rigid PBR material, normal texture, metric granular chart, opaque
foreground, PRISMA HDR storage target and automatic tile scheduler.
Explicit direct-draw/LOD0 mode isolates the first production raster gate;
no graph/VT/GI/STRATA/ICB acceptance is implied. Eight real 96x96 captures
cover material off, native analytical, local 2x2 and 4x4, repeated 4x4,
unsupported custom opaque fallback, and a 10x closer native/local pair.
Require complete encoded replay at the requested rate, actual HDR
changes, exact native depth preservation, unchanged pixels outside the
one centre tile, ordinary blocker preservation, repeat and fallback
parity. Save display PNGs and print known renderer/PRISMA memory counters.
The memory counts are not physical VRAM or measured GPU timing.

Run the new targeted test before relying on the updated focused runner.
It is opt-in via AIVERSE_MACRO_GPU_TESTS on macOS and included in
acceptance.py metal mode. PNGs are written to the build directory
macro-renderer-metal-captures. The small deterministic view is a
correctness fixture, not a representative performance benchmark or a
complete human visual review. Stage 18B1 has not been run on hardware
at authoring time. Stage 18B2 must cover camera transitions, additional
materials/tier/LOD routes, multi-view and measured GPU performance;
Vulkan production scene acceptance and merge audit remain pending.

### Stage 18B2a — production multi-view motion and GPU timing

`macro_renderer_multiview_metal` reuses the Stage 18B1 metric granular
scene through a test-only shared fixture header. Three stable PRISMA
view IDs share one production Renderer3D and scratch pool, with distinct
output targets and fixed render order. The same 192x192 approach/pan/
retreat trajectory (10x orthographic zoom) is rendered for material off,
native analytical MACRO, and automatic local replay. Each phase has
24 warmup and 60 measured submissions, three views each. No image or
geometry readback, explicit GPU idle wait or CPU frame-time substitution
inside the measured sequence. Real scoped GPU timestamps bracket each
view's renderer + PRISMA resolve, with unique query tags and completed
results fed back into the existing per-view MACRO governor during the
local phase. The test rejects unavailable scopes and requires at least
54/60 valid measured samples per phase/view. Invalid/missing results
remain visible; no synthetic zero or whole-frame timing replacement.

Require complete supported scene inventory, bounded planned/encoded
work, all three current contenders, at most one granted tile per view
after discovery, and at most two total encoded tiles per submission.
Every view must encode work and receive fresh timing evidence. Report
grant/deferral counts, longest no-work gap, tier distribution, allocation
reuse, mean/p50/p95/max GPU scope time and known renderer/PRISMA owner
memory peaks. No absolute performance threshold is asserted yet: this
is a small deterministic correctness and measurement fixture, not a
production game benchmark, equal GPU-time guarantee, or physical VRAM
measurement. The previous pixel/depth oracle remains an independent
test. Native results, further material/derived-relief/tier and STRATA
tests, camera cuts/resizes, Vulkan and visual review remain pending.

### Stage 18B2b1 — native material caps, resident relief and portable STRATA

The independent `macro_renderer_materials_metal` test uses a real uploaded
periodic normal texture, keeps the exact source generation available to
the existing resident authoring transaction, stages and commits one
derived RG16 chart, and verifies pending and published chart reuse.
No draw-time bake or GPU readback of source normals. Explicit material
caps select base, Macro1 colour-only, Macro2 normal-derived positive
height, and Macro3 composite grain+height. These are authored cap
transitions, not a claim that the renderer automatically switches
logical tier names by camera distance. Require real native depth
advance for Macro2/3, exact local depth preservation, actual composite
HDR refinement, and unchanged pixels outside the centre tile. Smooth
height-only local replay may produce no changed FP16 pixels; the real
native depth advance and encoded 2x2 replay are independently required.
Test explicit cap downgrade/promotion, stale normal-scale fallback,
retire/recreate view IDs and odd 97x95 viewport. Capture real PNGs.

Separately, stage an exact parent/leaf STRATA hierarchy for the prior
granular PBR fixture using the existing PortableSource, original pooled
vertex allocation and selected sidecar index binding. Require distinct
two- and four-primitive frontiers, native source/parent/leaves HDR/depth
parity and real local replay with each selected command inventory. This
is the CPU-selected portable STRATA path, not Vulkan GPU-authored
indirect or simplified mesh parity. The derived relief image in an
ordinary portable alias is marked borrowed without a file-cache lease;
the conservative resident-height admission may reject it. Do not
claim combined derived-relief/STRATA support or weaken ownership to
pass a test; a verified source-owned alias resource contract is still
needed. The test uses ordinary granular MACRO for STRATA. New native
fixture is authored, not executed; native Vulkan, visual review and
release gates remain pending.

## Verification

Focused CPU/recording-RHI/source and shader compiler fixtures:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_tests aiverse_macro_material_tests aiverse_macro_scene_tests aiverse_macro_virtual_points_tests aiverse_macro_screen_tests aiverse_macro_appearance_tests aiverse_macro_appearance_shaders_tests aiverse_macro_analytic_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(reference|material|scene|virtual_points|screen|appearance|appearance_shaders|analytic|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

With a Vulkan-enabled configuration the appearance and analytic shader fixtures additionally
compiles GLSL ES 3.00, GL 3.30 and Vulkan SPIR-V (regular and MRT permutations).
Without glslang it checks source injection and CPU ABI only. MSL is checked
as source text, not native shader execution. The optional Stage 07B fixture
checks actual compute parity on Metal/Vulkan:

```sh
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/macro -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_gpu_screen_metal$' --output-on-failure
```

On Vulkan use aiverse_macro_gpu_screen_vulkan / macro_gpu_screen_vulkan.
Tests have not run in this stage. No full repository build, hardware
execution, real visual capture, measured performance or main merge acceptance
is claimed. See docs/features/macro-microgeometry.json.


### Stage 18B2b2 — certified MACRO/STRATA source aliases

PortableSource issues a weak, device/thread-bound proof of the original Model
and its geometry/material epoch. A source change, destruction, move or sidecar
shutdown invalidates it. MACRO checks both alias descriptors against the original
normal/height slots and applies the original owner/physical-generation guards.
No fake texture-cache lease, extra height texture, VB or draw-time bake. The
proof is CPU provenance only; source GPU retirement still belongs to the host.
GeometryScene reuses only a live staging generation. Explicit dedicated and
CPU-MDI pooled Metal fixtures verify both index allocations independently.
The user-reported 18B2b1 run compiled and passed all resident material cases;
its pooled assertion failed because the default Metal RHI MDI opt-in was absent.
18B2b2 native Metal and recording regressions subsequently passed (see Stage 18B2c evidence); cross-platform and release gates remain pending.


### Stage 18B2c — Vulkan production scene acceptance

User-reported targeted Stage 18B2b2 run for requested c73bd13f: strata_portable PASS 1.06 s, dedicated Metal PASS 1.46 s, pooled Metal PASS 10.23 s; 3/3, total 12.79 s, Apple M3 Ultra, zero pipeline failures. Combined derived relief and exact parent/leaf native parity and local replay PASS in both allocation modes. No revision stamp, raw JUnit or PNGs supplied.

Vulkan now admits transfer-source usage for compatible stored, single-sample
2D D32Float depth attachments only after querying exact combined image usage.
The diagnostic copies raw depth aspect to host-visible staging, restores the
shader-read layout and uses the existing bounded fence-owned texture read queue.
Reject unsupported formats (including D16/D24), nonstored depth, wrong texture
or active pass; no conversion, synchronous wait or production readback.
Reuse the same native scene/material tests on Vulkan, with actual backend clip
depth convention and explicit dedicated source allocation. Require the exact
D32 clear probe plus all selected native/local HDR/depth and source-alias oracles.
The focused runner includes strata_portable and strict scene/material evidence
markers. Vulkan execution can still be software; report native device name,
not physical hardware claims. Native compile/run, visual review and broader
release gates remain pending.


### Stage 18B3a — projected native logical detail admission

User-reported revision-stamped full Metal focused acceptance PASS at e5f88fa272f1, source_identity PASS, Studio 4/4 (material schema 0.19 s, MACRO patch 1.02 s, PBR adapter 4.50 s, session 22.64 s; total 22.67 s). Evidence directory macro-e5f88fa272f1-20261201T112138Z-9_febee4. Raw JUnit and images not supplied; Vulkan not run.

Opt in with AIVERSE_MACRO_AUTO_DETAIL=1 or Renderer3D::setMacroAutoDetail
for the current view after beginScene. Existing authored cap remains a
maximum. For calibrated world-metric charts, estimate an upper projected
pixels/metre over the selected primitive bounds and actual viewport.
Select colour, continuous height and granular work independently at their
shader zero-contribution thresholds (2 px first colour band, 1 px chart
pitch, 2 px max grain diameter). The actual fragment derivatives retain
smooth fading and precision/physical checks. Base, colour, height and
granular/composite report logical 0/1/2/3; a missing feature can skip a tier.
Unknown bounds/eye crossings/GPU LOD/deformation preserve the authored
admission. Mixed instance/MDI batches union possible routes rather than
downgrading a near instance from the first far member. Local tile replay
uses the exact recorded permutation with resource checks, not a cropped
projection or per-member tier reselection; priority/rate use actual tier.
CPU and native regression authored; automatic policy remains explicit
opt-in pending hardware, visual/temporal review. No ECS or disk schema
changes. No universal per-pixel tier histogram or measured speedup claim.


### Stage 18B3b — matched zoom trajectory oracle

User-reported targeted Stage 18B3a Mac run on requested d15273ba: macro_material, macro_renderer_materials_metal and macro_renderer_materials_pooled_metal PASS 3/3, total 2.63 s (CPU 0.89 s, Metal aggregate 1.71 s, pooled 0.42 s). Seven evidence-reader tests OK (0.014 s); catalog validated 310 skills and isolated library mappings. Supplied excerpt omits revision stamp, individual tier/zoom captures and raw JUnit; no Vulkan execution reported.

The native material fixture now uses one unchanged composite profile and a
fixed 96x96 viewport over an 80x orthographic approach/retreat. It samples 25
logarithmic poses and six additional poses bracketing the three projected
admission thresholds (31 total). At every pose compare automatic admission
with the full authored composite native route: identical coverage, at most
two native float32 depth ULPs, finite HDR with a per-component bound of
0.003 + 1% of the larger absolute linear value. Require ordered transitions
through all four encoded tiers and exact HDR/depth parity at every reverse
pose. Display-byte differences are recorded, not a post-process quality gate.
Save actual reference/automatic/retreat PNGs and metrics.csv in zoom-sweep
under the fixture capture directory. This is a sampled native correctness
and image review aid; diagnostic waits are permitted between captures, no
live temporal/performance or human visual review claim. Native new tests
remain unexecuted at authoring time.

User-reported clean Metal targeted rerun: PASS 2/2, 14.04 s wall. Both
mandatory matched zoom and reverse-pose oracles completed. Archive creation
reported successful; no PNG/CSV bytes or exact error maxima available for
visual review. Current-code full focused acceptance and Vulkan remain open.


#### Supplied capture review — sampled parity PASS

Supplied macro-zoom-review.tar.gz inspected, SHA256 760d85d26231b9ffa437e06121c9cf8c2fd41f8d3b64d80854c7cd2bb41b033e. Archive contains exactly 186 expected 96x96 RGBA PNGs and two identical 31-row metrics CSVs. Both modes select tiers 0/1/2/3 for 2/9/7/13 poses, with monotonic transitions at pose indices 2, 11, 18. CSV reports hdr_max_abs=0 and depth_max_ulps=0 at every pose. Independent PNG pixel comparisons: all 93 Dedicated/Pooled corresponding captures identical; each mode auto/full max absolute channel difference 1/255 across 31 pairs; auto/retreat max 1/255 across 31 pairs (one exact PNG pair). Alpha unchanged. All PNG sequences visually inspected through contact sheets; no obvious route-switch pop or coverage loss at the sampled positions, the grain pattern emerges on approach. Near captures show regular spacing, rounded flat-looking grains and low-contrast synthetic yellow material. This is PASS for the sampled fixture's visual parity, NOT a photorealistic sand/material quality signoff, real-time temporal proof, or independent raw HDR/depth verification (raw attachments absent, CSV supplies those metrics). Higher resolution, oblique views and realistic material/light examples remain needed for production appearance review. Vulkan and final regression/merge remain pending.


### Stage 19A — Full-HD material gallery

Stage 19A adds an opt-in native Full-HD procedural material review fixture: sand/concrete/rust use granular composite, stone/wood use normal-derived continuous relief. Distinct periodic generated sRGB albedo, tangent normal and metallic/roughness textures, real resident normal solve and exact uploaded-generation publication; two matched native off/auto renders at four poses per swatch (front overview, oblique/raking, extreme close and unsupported grazing). Actual HDR/depth and coverage checks; exact native capture PNGs, source map previews and CSV. No change to production shaders/runtime, no external photogrammetry or quality/performance signoff. New native compile/run NOT RUN.

Use CTest macro_renderer_gallery_metal (or macro_renderer_gallery_vulkan)
with existing material binary and dedicated gallery mode. Full-HD captures
are deliberately separate from the small correctness fixture; add --gallery
to the focused runner to include them. Require one actual logical tier-2/3
encoded model member, identical base coverage, finite HDR, <=2 ULP backward
depth error, visible positive relief and colour in supported views, no
positive depth advance >2 ULP at the unsupported grazing angle. The
macro/disabled material pairs retain identical authored PBR inputs.
40 native display PNGs, 20 source-map PNGs and 20 metrics rows per backend.
Source maps are diagnostic procedural swatches, not scanned reference data.
No high-res GPU-time claim; readback and GPU idle between captures permitted.


### Stage 19B1 — versioned varied analytical grain layout

User-reported Stage 19A targeted Metal gallery PASS 1/1 at requested 9d44939a (7.52 s wall, 7.49 s test time, not measured GPU scope). All 20 matched Full-HD views completed; wood grazing covered 2073600, changed 2073577, nearer 0, backUlps 1. Evidence parser 8/8 OK (0.034 s), catalog 310 skills validated. The Full-HD archive has not been supplied; no visual-quality acceptance or Vulkan run claimed.

Stage 19B1: opt-in grain.layoutVersion=2 in existing v1 MACRO material, default 1 preserves legacy authored algorithm. Wider bounded jitter [.08,.92], independent height multiplier [.55,1], deterministic in-plane orientation from canonical cell hash; keep ellipsoid and material metric, stable IDs, positive depth bound, existing 64-candidate cap. Native U6 reserved keys.w, exact batch hash/equality, JSON/glTF/library and Studio inspector integration. CPU/source tests, native repeat/local/exact portable STRATA parity, additional Full-HD layout1/2 A/B captures for granular materials. Not blue noise, nonellipsoidal grains, anisotropic fibre BRDF, measured performance or visual quality signoff. New build/run NOT RUN.

Layout 2 may overlap neighbouring cells; the existing nearest positive ray
union selects the visible surface, not additive height. Standalone layout 2
uses the swept cell window, just as composite does, with a conservative
radius bound. Legacy standalone retains the 3x3 stencil. Reject an oversized
window before evaluating any candidates; keep base/substrate on rejection.
Grain-local pigment is evaluated in the rotated axes; tangent normal is
rotated back before existing PBR shading. No new GPU ABI bytes, meshes,
textures or ECS entities. This setting applies to the live analytical
material kernel, not the separate offline/reference point planner.
Studio material inspector accepts integer 1/2; inherited/dormant JSON
retains its field and validates at the existing boundary. Layout2 gallery
adds 12 native PNGs and layout2.csv alongside the original 40/20 captures.


### Stage 19B2 — bounded rounded-facet analytical grains

Stage 19B2: opt-in grain.layoutVersion=3 extends varied layout 2 with a convex rounded-facet grain, the intersection of the unit ellipsoid and five deterministic per-cell half-spaces. In normalized ellipsoid coordinates four oblique upper planes have offsets .68–.92 and one top plane .72–.96. Clip the complete ray interval; active exit gradient produces the actual surface normal, transformed by inverse radii and in-plane orientation. Entire grain stays within original ellipsoid, preserving max radius, displacement envelope and 64-cell candidate cap. Five extra bounded plane tests per intersecting layout3 candidate; no mesh, textures, new GPU ABI bytes, or per-grain persistent allocation. Layout1/2 remain authored options; version3 uses the same canonical sites as version2. CPU geometry and shader-source assertions, native standalone/anchored repeat/local/STRATA parity, additional layout3 Full-HD A/B captures. Stage19B1 and 19B2 compile/native results not supplied or executed in this authoring turn.

The existing material/Studio grain.layoutVersion field now accepts integer
1, 2 or 3. Default 1 is unchanged. The five planes cut rather than extend
existing ellipsoid volume; overlap is still resolved by nearest positive hit.
Lower hemisphere/base coverage and existing grazing fallback remain intact.
No claim of arbitrary fractured polyhedra, natural grain packing, tilt,
contact self-shadowing, measured GPU cost or artistic quality. Gallery
compares layout2 against layout1 and layout3 against layout2 using the same
source chart, camera and light. Adds 12 native PNGs plus layout3.csv, retains
prior 52 rendered PNGs and 20 source maps. Total 64 render PNGs + 20 sources.


### Stage 19B3 — bounded grain micro-shadows

Stage 19B3: opt-in grain.microShadowStrength [0,1], default zero, real short-range direct directional sunlight visibility over the same analytical upper-half ellipsoid/facet solids as layouts 1–3. Uses canonical hashed sites, actual receiver from the primary ray (base/substrate/grain), same height anchors and footprint fade; excludes winning grain ID, traces bounded positive interval with .002-cell bias, max 3-cell reach and 32 candidates, fades horizon cos .12–.25 and terminal range 2.5–3 cells, returns fully lit on incomplete candidate/anchor query. GLSL/MSL multiply existing direct sun shadow factor, not albedo, AO, depth, or ordinary ambient; subtractive lightmaps skipped. Existing U6 pigment.z, exact batch hash/equality, JSON/glTF/library/Studio inspector. CPU reference and native standalone/anchored depth and colour oracles, no-sun identity, repeat/local/STRATA parity, additional Full-HD shadow on/off pairs and evidence markers. No new mesh, texture, ABI size, persistent objects, or claim of global AO, point-light microshadows, substrate occlusion, area-light penumbra, measured performance, or physical GPU PASS. 19B1–3 native compile/run pending.

The material's grain.microShadowStrength defaults to 0; existing materials
retain the unshadowed direct-light route. 1 uses the full bounded visibility
weight. The light segment intersects the actual clipped solid for layout3,
not an enlarged ellipsoid proxy. Anchored grains reuse the signed derived
chart, not a second height solve. This is grain-to-receiver visibility,
not full height-field self-shadowing. The existing camera-angle and
screen-footprint guards still apply. The secondary query is independent
of scene shadow maps (including the receiveShadow toggle); it acts only
on the directional sun in the native MACRO PBR permutation. Gallery adds
12 microshadow PNGs and microshadow.csv to the existing 64 rendered PNGs
and 20 authored source-map PNGs; total 76 rendered, 20 sources.

### Stage 19B4 — bounded cell-contained packed faceted grains

Stage 19B4 adds opt-in grain.layoutVersion=4: size-biased radius sampling t*(2-t), same deterministic orientation and facet clipping, and center sampling inside the exact rotated ellipse's per-axis projected extent. For maxDiameter<=cellMetres, footprints are confined to canonical cells, with no projected overlap. One site per cell; density holes, aspect and height remain authored. CPU primary and micro-shadow rays share material grain geometry; GLSL/MSL use identical radius and packed-jitter helpers before substrate anchors. No new mesh, persistent sites, buffer bytes, extra candidates, or true global close-packing claim. Native tests and 12 Full-HD layout4 comparisons authored; source build, GPU acceptance and visual quality NOT RUN.

Layout 4 is independent of MACRO1/2/3 zoom tiers. The packed layout rejects maximum diameters greater than the canonical cell size. Layouts 1–3 preserve their previous site/radius equations and defaults; packing does not rebake the substrate. `layout4.csv` compares the same cameras against layout3, preserving depth and coverage guards and all earlier gallery evidence. This increases the expected sum of unclipped ellipse footprint areas for nonconstant diameter ranges; it does not certify realized visual fill, eliminate holes or implement blue-noise/hexagonal/physical settling.

### Stage 19B5 — bounded grazing-angle relief

Stage 19B5 replaces the hard cos(view)>=0.6 gate with smoothstep(0.2,0.6,cos) for analytical grain layouts 1–4, continuous height, shared anchors and directional micro-shadows. Angular fade scales the height field and shading weight, not a truncated ray. Conservative L1 travel limits: 60 height texels, plus an 8-grain-cell substrate reserve in composite; grain height <=0.5 cell and angle fade keep the combined sweep inside the existing 64-candidate guard. Layout1 uses swept enumeration below cos=0.6. Preserve hard caps, base depth and source coverage, no extra buffers, no temporal or silhouette claim. Front-facing ordinary materials are unchanged where travel caps are inactive; unusually high relief can now be scaled even above cos=0.6 rather than returning an incomplete result. Five Full-HD poses per material, including active grazing yaw 1.14 and inactive horizon yaw 1.42; 25 base/auto pairs, 45 layout comparisons, 15 micro-shadow comparisons. CPU/source/evidence tests authored; compile, native GPU, catalog and visual acceptance NOT RUN.

The angular field is a view-dependent approximation, not physical geometry at arbitrary angles. At cosine <= 0.2 (angle >= 78.46 degrees from normal) displacement returns to zero; procedural base colour remains eligible. At cosine >= 0.6 (angle <= 53.13 degrees) the angular multiplier is one. At intermediate angles the height amplitude and grain normal/colour/shadow contribution smoothly decrease. Continuous traversal and grain anchors evaluate the identical faded height. Explicitly small CPU ray budgets may still return BudgetLimited. Existing front-coverage, depth, chart precision and numerical guards remain authoritative. No guarantee of monotonic per-pixel hit depth across disocclusions.

### Stage 19B6 — deterministic per-grain temporal prefilter

Stage 19B6: deterministic temporal-stability prefilter. Use each grain's actual minor diameter and chart footprint for its height and shading visibility; the material maximum remains only a conservative trace envelope. Smoothly attenuate grain normal and pigment by the normalized clipped upper-half ray chord near a tangent hit. Depth remains the actual admitted nearest ray hit, not a blended or invented depth. Directional micro-shadow rays use the same per-grain height and filtered chord; strongest weighted blocker wins, no additive shadow or nearest-tangent masking. CPU and MSL/GLSL parity, stable hashed identities, existing 64/32 candidate limits, no new buffer/history, no ABI or material schema change. New CPU tests and nine-pose native subpixel pan/reverse capture plus CSV; adjacent-frame HDR differences are diagnostic, not measured flicker suppression. Compile, Metal/Vulkan, catalog and visual acceptance NOT RUN.

The minor-diameter filter is conservative for an anisotropic grain: the angular and footprint smoothstep scales the physical height before both intersection paths. The normalized chord filter is a one-sided shading approximation, not an exact coverage integral; overlaps and facet boundaries may still change visible identity. There is no temporal reprojection or disocclusion history. Source coverage and native depth guards remain authoritative. The nine-pose motion fixture records actual changed HDR pixels and requires exact repeat at matching return poses; motion itself is not a flicker error.

### Stage 19B7a — canonical temporal history admission

Stage 19B7a: canonical PRISMA temporal integration for static MACRO surfaces. Track actual encoded main opaque MACRO members with a bounded order-independent CPU fingerprint of applied route, source geometry/material revisions, buffer/range identity, GPU material state and world transforms. Pass via PostFrame into the existing per-view TemporalView; reject canonical HDR history on changed membership, transform, tier, material, unknown GPU-selected frontier, deforming/overridden source or local replay. Suppress inaccurate base-plane rigid/cutout velocity overlays only for marked MACRO depth members while canonical temporal is requested, allowing the existing actual scene-depth camera reprojection instead. Existing camera cuts, depth/neighborhood/reactive confidence, history quotas and retirement remain authoritative. No extra history textures or per-grain allocations. Whole-view conservative rejection, not motion-compensated moving grain reprojection; existing FP16 history depth cannot certify microscopic receiver identity. CPU fingerprint tests and 12 native jittered temporal captures (pan, movement, material, tier, off, cut, interleaved views) with actual resolve/admission stats authored. Compile/native GPU/catalog/visual acceptance NOT RUN.

The fingerprint uses two 64-bit commutative sums and count; it is a conservative change detector, not a collision-free identity or pixel-coverage proof. Camera pan does not alter it; actual camera motion and depth rejection remain PRISMA's responsibility. A MACRO model that moves every frame may reseed the whole view each frame, including unrelated objects. When canonical temporal and shutter blur are both enabled, MACRO depth members use camera-only rather than base-plane object velocity until exact displaced motion exists. Ordinary non-MACRO motion overlays remain unchanged. No DLSS or legacy ScreenLighting history integration. Dynamic lighting, view-dependent micro-shape, non-MACRO occluder changes and same-handle edits without revision notification still rely on canonical temporal confidence. No microscopic depth precision, per-pixel provenance or flicker quality claim.

### Stage 19B7b1 — bounded rigid displaced-depth motion

Stage 19B7b1 adds a bounded displaced-depth rigid motion route in canonical PRISMA. On a freshly cleared isolated scene attachment whose complete actual main-opaque command inventory consists only of one stable rigid MACRO node (up to 32 direct/canonical/CPU-MDI members), record a separate pose-free source/material/tier fingerprint and its rigid world matrix. Both prior and current proofs must match. Compose previous camera projection * previous world * inverse current world and use that same matrix for the existing actual depth-derived motion vectors and prior-depth validation. Suppress conflicting object overlays for this exclusive route and disable the jitter-only neighborhood depth rescue / previous sky acceptance during mapped motion. No new GPU texture, pass, shader ABI size or per-grain state. Moving isolated source retains history; mixed or uncertain scenes, local replay, scale/shear, material/LOD change and camera cut retain conservative rejection. CPU displaced-point transform oracle and native translated/rotated/mixed/interleaved-view admission fixtures authored; compile, GPU, catalog and visual acceptance NOT RUN.

The certification is intentionally narrow: all source ModelItems must have the same nonzero persistent entity/node/model and proper rigid transform; every item must have exactly one actual selected main opaque CPU command with the admitted analytical mode. No ordinary mesh, extra model node, custom/overlay draw, mirror, scene capture, G-buffer split, GPU-selected frontier or local replay may participate. The CPU fingerprint excludes world pose only in the separately certified path; ordinary Stage 19B7a stamps still include it. Current and previous proofs belong to the same PRISMA history, and resize/cut/invalid history never authorizes reuse. A current depth sample is mapped to the previous pose, not to an independently evaluated previous view-dependent grain. The shared motion texture still uses FP16 and history depth remains FP16. This is not arbitrary mixed-scene motion, exact prior grain ID matching, per-pixel disocclusion certification or proof of flicker reduction. Next: per-pixel source provenance and local rejection for multiple objects.

### Stage 19B7b2a — native receiver identity producer

Stage 19B7b2a: opt-in native-centre temporal receiver producer (AIVERSE_MACRO_TEMPORAL_RECEIVERS=1). Reuse sealed actual main-opaque CPU-selected commands and existing MACRO native-centre model shader with identity crop. Rigid opaque model-only scene, up to 32 sources, <=1920x1080 pixels by area and <=32 Mi raster sites (conservative member*pixel budget); reject GPU-selected, custom, translucent, unsupported or incomplete sources and duplicate identities. PRISMA size cache owns one RGBA32F current metadata target (16 bytes/pixel), reuses scratch depth; no separate history texture. Metadata is replay depth, exact low/high owner words, ordinary/analytical route state. Synchronous PostFrame borrows frame-local owner->stable entity/node/model/primitive/range key, pose-free revision and world transform, tagged with exact view/fence/frame/extent and original native depth. CPU decoder checks coverage, two ULP native depth agreement, integral owner words and route; matching previous source compares stable key/revision, not transient owner. The production temporal resolver reports encoded publication only; previous pixel identity, local history rejection and multi-object GPU motion consumer remain pending. CPU contract tests and native two-owner readback/depth oracle authored. Build, native GPU, catalog and visual acceptance NOT RUN.

The native-centre replay retains selected draw order, including ordinary model occluders. Replayed depth is not a proof of identity at coplanar ties; require further receiver validation before temporal use. Unsupported scenes, missing current/previous provenance and disabled mode retain Stage 19B7a/b1 behavior. The owner words are frame-local source tokens, not persistent object IDs. Do not retain borrowed table spans or metadata handles across resolve, or reuse the scratch depth as history. Direct canonical PRISMA only; legacy/wrapper paths remain inert. Max per size RGBA32F metadata is 33,177,600 bytes at 1920x1080, accounted in the existing Sized target cache, with its LRU/fence retirement. No per-grain identity or independent previous view-dependent hit solve. GPU depth and owner readback acceptance remains pending.

### Stage 19B7b2b — receiver-aware temporal resolve

Stage 19B7b2b: opt-in receiver-aware canonical HDR temporal resolve, no second colour history. One extra RGBA32F validated receiver history per admitted view (stable output grid, native D32 depth, exact previous owner words and route), written after use. CPU bounded mapping of up to 32 actual current/prior stable source keys and pose-free revisions to previous rigid receiver projections, independent of frame-local owner order. GPU reconstructs actual displaced native depth texel point, computes per-receiver velocity in the canonical resolve (not an exported motion texture), maps previous HDR taps to their prior owner words, rejects unknown/mismatched owner or route, out-of-bounds/background and prior FP32 depth mismatch. Current bilinear mixed-owner footprint rejects history; no jitter neighborhood depth rescue or cross-owner sharpening in this mode. Material/LOD revision change rejects only that source when remaining mappings valid. Same existing HDR colour ping-pong and per-view cut/resize/retirement, optional metadata stored after consumption; owner history included in memory accounting, total per-view history quota 32 B/px, <=4 live receiver histories. Native 1:1, no DoF/shutter blur/raster supersampling on this optional route, existing producer limits/flag and conservative fallback retained. CPU mapping/quota tests and native independent mixed rigid motion, actual local cold-HDR equality on edited source, view/cut/opt-out readback fixtures authored. Source build, shader compilation, GPU, catalog and visual acceptance NOT RUN.

The local variant computes motion from the current actual depth and previous rigid transform, not an independently solved prior grain or exported shutter-blur velocity. A previous tap must match the mapped previous owner, route and full-depth tolerance min(authored threshold, 0.0001 device-depth). Depth matching cannot certify exact prior grain ID or coplanar ties. Current four-tap footprint validates each participating native depth/owner; unsupported or failed metadata path falls back to existing whole-view conservative policy. At Full HD the additional per-view metadata history is 31.64 MiB, total canonical HDR+receiver history 63.28 MiB, plus existing size-shared raw metadata 31.64 MiB; four-live-view cap is not a bound on pending retired or driver allocations. No default enablement, no local-tile/STRATA GPU-selected/deformed/transparent/arbitrary mixed scene support beyond admitted producer. Diagnostics indicate encoded passes and CPU mappings, not GPU completion or accepted-pixel counts. Actual temporal quality and hardware performance require native acceptance.

### Stage 19B8a — compact temporal history and adaptive replay admission

Stage 19B8a: lossless compact receiver temporal history and early/adaptive replay admission. Preserve raw current native RGBA32F receiver metadata; replace only verified previous receiver history with RGBA16F storing three exact numeric integer chunks (11+11+10 bits of native D32) and 2*bounded owner+routeBit, zero invalid. No depth quantization or reliance on half NaN/subnormal payloads. Validate compact source IDs 1..32 and decode prior taps before existing owner/route/depth checks. Private metadata 8 B/px instead of 16; total camera-private history quota 24 B/px instead of 32. Existing certified exclusive rigid route bypasses full native replay even with multi-source opt-in. Before replay, reject unsupported output scale, local tile/raster SSAA, motion blur/DoF, quotas, live-view cap, preflight failure, unsupported capabilities and known adaptive memory pressure. Scoped GPU hysteresis counts only distinct fresh completed view queries: two samples >=1.25*authored target suspend extra replay, four <=0.8*target recover; no synthetic timing and no default enablement. Existing canonical fallback and fence-retirement preserved. CPU bit-roundtrip and governor tests, native actual half readback exact D32 bits, isolated bypass and quota fixtures authored; source build, shader compile, native GPU, catalog and visual acceptance NOT RUN.

At Full HD, private HDR ping-pong remains 31.64 MiB, compact previous receiver history is 15.82 MiB (previously 31.64), and the shared raw current receiver target remains 31.64 MiB. Combined known colour/receiver images for one mixed view: 79.10 MiB instead of 94.92; excludes scene depth, scratch, pending retired bytes and other resources. Metal currently rejects typed R/RG render targets; use existing RGBA16F without broadening the RHI or introducing depth approximation. GPU subnormal/FTZ and actual bit-exact target behavior must still be verified natively. Governor pauses only the optional receiver path, holds pressure state until fresh recovery samples, and reseeds metadata on resumption. It does not measure isolated MACRO GPU time, infer timing from CPU or guarantee speedups. No new resource owner, no current-frame raw compaction or elimination of replay in admitted mixed scenes. Scope remains explicit opt-in, rigid native 1:1, no arbitrary mixed/deformed/STRATA GPU-selected scene support.

### Stage 19B8b1 — native receiver MRT

Stage 19B8b1: experimental native receiver MRT (AIVERSE_MACRO_TEMPORAL_RECEIVERS=1 plus AIVERSE_MACRO_TEMPORAL_MRT=1). Homogeneous RGBA16F scene colour and compact current receiver metadata share the actual native depth attachment and the original sorted opaque direct geometry sequence. The fragment-only permutation leaves vertex source and PBR colour expressions unchanged, writes exact packed depth/owner at every return, retains programmable depth only for modes 2–4 and ordinary fixed-function depth for 0/1. Preflight every supported source and permutation; preserve checked source order/ranges, commit actual command provenance only after complete encoding. On partial failure clear native colour/depth and continue normal renderer then legacy replay; no partial receiver publication. PRISMA same size-cache role switches raw FP32 replay vs compact FP16 native MRT with fenced retirement; temporal store/resolve decode the current format and keep prior history interoperable. Isolated rigid fast path still bypasses both. Initial gate: complete model-only rigid opaque direct scene, authored tier caps, no instancing/MDI/GPU selection/auto detail/geometry clusters/conflicting G-buffer or custom passes. No separate geometry replay on successful native path; one extra attachment, existing receiver history store retained. At Full HD current+prior compact metadata and HDR ping-pong total 63.28 MiB (known image bytes, not total VRAM), vs 79.10 for compact-history replay. Shader source tests for modes 0–4 and native mixed motion HDR/depth/owner parity plus fallback/format transition fixtures authored. Compile, native GPU, catalog and visual acceptance NOT RUN.

The first route is deliberately opt-in and only replaces a complete direct-only original sorted draw sequence. It does not silently disable batching or change projected detail admission to qualify. Main receiver metadata is produced by the actual depth-winning fragment, not an extra geometry pass; the existing current/native depth guard and previous-owner checks remain. Failed optional work may cost an attempted prefix plus normal fallback; no performance gain is asserted until measured. Both current metadata formats reuse one cache role; pending retired bytes and other resources are excluded from the image arithmetic. No new RHI mixed-format support, no implicit Mesh/STRATA/transparent or G-buffer integration. Previous exclusive single-node motion remains cheaper. Native shader compilation, packed depth, parity, actual motion stability and timing acceptance remain pending.

### Stage 19B8b2 — native CPU-instanced receiver MRT

Stage 19B8b2: extend experimental native receiver MRT to actual CPU-instanced direct batches. Share the original sorted contiguous batch boundaries and instance limit with the ordinary renderer; certify exact geometry/ranges, rigid members and homogeneous material grouping, reject rather than regroup. The existing per-instance 144-byte U0 lod.z (unused when material palettes are excluded) transports exact compact owner IDs 1–32 through existing flat varyings; route is common per batch in U7. No new vertex outputs, mesh, texture, U0 stride, or per-instance GPU allocation. Preflight every source and native permutation, issue one checked indexed draw per original batch, publish one source/ordinal per member and actual batch/draw counters only after all batches succeed. Failure clears native colour/depth and returns to ordinary rendering/replay. MDI, GPU-selected ICB/STRATA, automatic detail, nonrigid or ambiguous geometry remain unadmitted. Source shader tests now cover 1 and 32 instances and existing GLSL/SPIR-V compile checks; native oracle authors real same-primitive/material two-instance HDR/depth and per-pixel stable owner parity against raw replay, independent motion, actual instance statistics and MDI fallback. New compile, GPU, performance and catalog results NOT RUN.

### Stage 19B8b3 — native CPU MDI receiver MRT

Stage 19B8b3: native receiver MRT for one deterministic homogeneous same-Model CPU MDI group (max 32 members, actual primitive-run threshold, modes 0–2). The ordinary cache-miss and native paths share the ordered CPU command packer; exact firstInstance, instanceCount, vertex/index ranges and primitive order preserved. Native uses the existing snapshot-on-update indirect buffer and real RHI multi-draw submission, not per-source draws. Native receiver route is compiled as a literal, eliminating U7 and avoiding Metal buffer 8 conflict with ICB PBR argument textures. Metal admits only marked homogeneous RGBA16F two-target receiver permutations; stale U7 snapshots no longer overwrite the PBR fragment argument table. Complete transaction publishes per-member identity, actual indirect and instance counters after success; failure clears scene colour/depth then resumes original renderer/replay. Multi-group, cross-model, adaptive/palette/VT/height, GPU-selected paths remain fallback. Authored source checks and native 16-run/32-member mixed motion HDR/depth/owner/readback parity with actual MDI counters. Pooled Metal mandatory evidence; Vulkan capability-conditioned. Build/shader compile/Metal/Vulkan/catalog NOT RUN.

### Stage 19B8b4 — mixed CPU groups and height MDI

Stage 19B8b4: native compact receiver MRT consumes a bounded ordered sequence of direct, CPU-instanced and same-Model CPU MDI groups. The ordinary and certified scans share exact compatibility predicates, group cap and primitive-run threshold; native preflight rejects any unsupported member/group without regrouping, and stages one immutable command list per MDI group. firstInstance is local to its original instance array; owner remains frame-local per source. Reuse snapshot-on-update indirect buffer with separate submissions, commit counters/source table only after complete encoding. Existing Metal PBR argument table now exposes resident height tex13 at ID 26 for modes 3/4, with mutually exclusive direct texture declaration, explicit fragment residency and mandatory PBR ICB pipeline. GPU-authored ICB refuses these CPU-only permutations. No extra texture/mesh, U0 stride or receiver-history change. Authored two-group 32-member height/composite case and 19-member mixed direct/instanced/composite MDI case, native HDR/D32/source/motion and actual submission-count oracles, strict capability-specific evidence. Adaptive/palette/VT/cross-model MDI, automatic detail, GPU-selected and nonrigid sources remain fallback. Build, shader compiler, Metal/Vulkan, performance and catalog NOT RUN.

### Stage 19B8b5 — GPU-selected STRATA receiver MRT

Stage 19B8b5: extend native receiver MRT to Vulkan GPU-selected STRATA. Share the exact ordinary pass/pose/material/source-revision packet admission, borrow the existing guarded GPU-authored indirect buffer and capacity unchanged, and bind one original source instance with frame-local owner. Do not read back, reconstruct or reselect the GPU cut; validate command extent/budget and reject ambiguous CPU grouping of a packet. Commit actual GPU submission counters/provenance only after complete transaction; no estimated triangle count. GPU frontier identity is not stable geometry: mark its source current-only even if a persistent entity ID exists; allow transient ordinary sources in the same STRATA transaction as current-only. Stable ordinary receivers still map independently, but current-only sources never map in either temporal direction; canonical fallback remains uncertain. GeometryScene retains persistentId=0 and existing selector/lifetime ownership. Authored CPU mapping regressions and Vulkan real pooled metadata/guarded compute parent-to-leaf, native HDR/D32/owner parity, cold-colour rejection, stable neighbor history, and wrong-view fallback; asynchronous cut readback diagnostic only. Metal STRATA GPU draw not supported by existing route, GPU ICB/automatic detail and adaptive/cross-model CPU selection remain fallback. Build, shader compiler, physical GPU and catalog NOT RUN.

### Stage 19B8b6a — native GPU ICB base receivers

Stage 19B8b6a: first native Metal GPU-authored ICB receiver integration for existing homogeneous rigid opaque base-material groups beside analytical CPU MACRO surfaces. Preserve the actual GPU-encoded token prefix/member order, followed by the same sorted CPU routes; reject any unresolved GPU single, overlapping CPU batch, heterogeneous/graph/VT/material palette/LOD group or failed ticket. Pack unique compact owner in the existing CPU-authored GPU instance snapshot lod.z (144-byte stride) only for opted-in bounded views. Validate source commands and exact owner mask, execute the original GPU ICB with its GPU_INSTANCE_BUFFER native MRT PBR pipeline, never expand into per-source CPU draws. Metal rejects CPU/height permutations and missing owner masks; consumed native tokens cannot rewrite in-flight uniforms/arguments during fallback (ordinary renderer uses its existing failure route). GPU ICB sources are current-only; stable CPU MACRO receivers retain independent history. No new persistent GPU allocations. Authored CPU owner-lane tests and a separate explicit physical Metal fixture comparing actual ICB prefix HDR/depth, unique owner readback, mixed-history rejection and opt-out; mandatory evidence parser marker. Active MACRO materials themselves are still excluded from GPU ICB; fused grain/height modes, heterogeneous/per-command ICB, GPU single route, automatic detail and cut-history certification remain future work. Build, shader compiler, physical GPU and catalog NOT RUN.

### Stage 19B8b6b — fused MACRO GPU ICB

Stage 19B8b6b: explicit AIVERSE_MACRO_GPU_ICB=1 enables homogeneous rigid built-in MACRO materials in the original Metal GPU-authored ICB route. Physical mode 1=colour, 2=grains, 3=height, 4=composite, retaining logical MACRO1–3. Existing GPU instance record and command token are unchanged. Shared exact material profile/normal/height/revision checks, fixed source ranges and live homogeneous resource ticket; no per-command PBR/VT, GPU LOD, automatic detail, graph or custom/deformed sources. Shader mode tag and shared U6 contract (48/112 bytes) enforce correct GPU-instance PBR argument variant. Height uses original resident linear RGBA8 chart at argument ID 26; explicit residency, no new textures. Native MRT preserves original token/member order, compact owner and actual physical mode. Source argument attachment for scratch provenance requires explicit fused certification and one fixed range; selected GPU receiver histories remain current-only. Protected consumed tokens cannot overwrite in-flight argument buffers on fallback. Real Metal fixture extended for all four modes, CPU/GPU ordinary/native HDR/D32 parity, actual token counters, owner and independent history checks, positive relief and disabled route. CPU ABI and source-provenance regressions plus strict evidence markers. Build, shader compiler, physical GPU and catalog NOT RUN.

### Stage 19B8b7 — automatic native receiver detail

Stage 19B8b7: one shared native/ordinary batch screen mask and analytical eligibility, original full-view resolution/metric projection, union over all actual members. Base/colour retreat retains opt-in native receiver MRT if a MACRO-capable material is present, and mode changes cannot match old receiver mappings. Fixed-range homogeneous Metal GPU ICB can select all physical modes including deliberate Base when mask=0; reject accidental base shader downgrade. CPU portable STRATA aliases use their actual selected primitive bounds and borrowed source proof, current-only history because index offsets may be reused across cuts; Vulkan GPU-selected STRATA and unknown LOD retain authored detail conservatively (no readback or CPU cut selection). Authored approach/retreat and physical ICB four-tier regressions, CPU mask/admission tests and strict evidence. Existing rigid fast path, quotas and unsupported-route fallback retained. Build, shader compiler, physical GPU and catalog NOT RUN.

### Stage 19B8b8 — MACRO Focus (far defocus)

Stage 19B8b8: PRISMA MACRO Focus, a presentation-only far depth-of-field effect driven by the highest actually submitted logical MACRO tier and metric camera projection. The default follows submitted MACRO detail and centre D32. At close range the focal plane tilts about the camera horizontal axis. Outside the protected focal interval, the automatic circle of confusion grows gradually with metric separation and approaches its aperture limit in the far background. Full-frame overview remains sharp once the vertical half extent at focus reaches 18 cm. Set `AIVERSE_PRISMA_MACRO_FOCUS=0` to disable the default, or supply explicit per-view settings. Authored DoF and tilt-shift retain priority.

```cpp
// Per LENS/PRISMA view; global opt-in is not required for this override.
Prisma::MacroFocusSettings focus;
focus.maxBlurPixels = 18.f;          // 0..24 native pixels
focus.strength = 1.f;
focus.autofocus = true;              // current centre D32, target fallback
focus.focusDistanceMetres = 0.f;     // >0 sets fixed camera-space focus
focus.sharpRangeFraction = .20f;
focus.minSharpRangeMetres = .002f;
focus.fullBlurHalfHeightMetres = .02f;
prisma.setViewMacroFocus(viewId, focus);
// focus.enabled=false disables that view even if the global flag is set.
```


## Dense overlapping layout and optional fine height (demo integration)

Grain layoutVersion 10 is opt-in. Unlike layout 4, a candidate's rotated
footprint is not packed inside its own lattice cell. Diameter and height are
bounded by twice the canonical cell pitch. The visible surface is the
nearest positive-ray intersection of the overlapping analytical union
inside original source coverage; this is not particle simulation or
silhouette expansion. Layouts 1–4 retain their prior rules.

Dense visibility uses a 0.45–3 projected-pixel diameter fade and a
0.015–0.12 view-cosine fade. The swept interval is height-limited to
eight lateral cells in L1 distance, and the complete candidate window
remains capped at 64; the primary and micro-shadow paths share that
envelope. A filtered aggregate base material remains necessary beyond
the analytical distance.

Explicit normalHeight materials can optionally author
`fineRelief: {"subdivisionsU":4,"subdivisionsV":2,"amplitudeMetres":0.000005,"twoSided":true}`.
Subdivision counts are 1, 2, 4 or 8, and amplitude is limited to half the
authored displacement bound. Fine relief uses a seeded, periodic,
procedural bilinear height lattice over the original texels, not a new
texture or mesh. Fine amplitude fades before the 64-cell DDA budget is
exhausted or the fine pitch becomes unresolved. The CPU reference uses
an undeformed metric chart; the shader can handle moderate deformed
chart metrics through the Gram inverse. Two-sided charts trace positive
outward relief on each face, not a finite volumetric sheet. Unsupported
metrics/routes continue to fall back.

Dense and opt-in fine height receivers use a stable analytical light-space
receiver-plane gradient rather than derivatives across discontinuous
microgeometry hits. The demo additionally authors metric shadow-map
padding, bias and an adaptive local projection. These options do not
provide cascaded shadows or remove the finite raster coverage limit.
See the dense/fine/shadow handoff for numerical checks and pending GPU
acceptance.

### Stage 19B8b9 — MACRO autofocus adaptation

Stage 19B8b9: per-view GPU MACRO autofocus adaptation. Optional checked 1x1 RGBA32F ping-pong stores filtered and current metric focus plus filtered tier radius cap; no runtime readback. Default responseSeconds=.15 (0 stateless, 2 max), exponential time response, 100 ms delta cap and 2 s idle reset. Current and filtered focal planes both protected; radius can ramp up but never exceed the current tier cap. Fixed focus, disabled/failed/skipped passes, explicit cuts, resize, changed depth projection and unsupported RGBA32F do not reuse old state. Fenced retirement and per-view memory accounting; no changes to canonical colour/D32 history or geometry. CPU policy and actual native 1x1 readback/transition/interleaved-view/cut/opt-out fixtures authored; strict native evidence requires actual adaptation PASS, unsupported devices retain stateless runtime fallback but cannot certify this feature. Native compilation, shader compiler, physical GPU and catalog NOT RUN.

`Prisma::MacroFocusSettings::responseSeconds` sets the optical time constant. Set it to `0` for the original stateless autofocus. `macroFocusMeterEncoded` reports the committed 1x1 meter; `macroFocusHistoryUsed` reports encoded prior-state use, not a measured depth. `macroFocusHistoryForDiagnostics` returns a borrowed per-view handle only for an admitted frame; runtime never reads it back.

### Stage 19B8b10 — MACRO autofocus spot

Stage 19B8b10: foreground-biased nine-probe MACRO autofocus spot in the existing 1x1 GPU meter. Default autofocusSpotPixels=3 native pixels, integer 0..8, zero is centre-only; bounded to distinct pixels on tiny targets. Keep valid nearer centre; otherwise choose second-nearest valid D32 sample, rejecting a lone nearer off-centre hit and sky/invalid samples. If no eligible sample, use the existing camera target. Same jitter UV as native meter. At most eight extra depth fetches total per metered view per frame, no additional pass, texture, history bytes or runtime readback. Spot-spacing changes cold seed; far-only gather protects the selected current and filtered planes; when the centre is farther than a supported near edge it can intentionally blur. Stateless/unsupported meter remains centre-only. CPU spot oracle and actual near-edge versus far-centre native readback, raw HDR/D32 parity, and radius-change reset fixtures authored with strict evidence. Source anchor and manifest structure checked; native compilation, shader compiler, physical GPU and catalog NOT RUN.

`Prisma::MacroFocusSettings::autofocusSpotPixels` sets native pixel spacing (0 = original centre-only meter; default 3). `PrismaStats::macroFocusSpotPixels` reports the encoded spacing, zero for disabled/stateless fallback. The effect remains optional, native-size HDR only, and independent of MACRO geometry selection.

### Stage 19B8b11 — MACRO adaptive disk bokeh

Stage 19B8b11: deterministic equal-area golden-angle far bokeh in existing MACRO focus gather. MacroBokehMode LegacyRings=0 (24 taps), UniformDisk=1 (24 taps), AdaptiveDisk=2 (default, 24 to 48 taps). Second rotated 24-site group ramps by smoothstep at native CoC radius 8..16 px, not a hard weight switch; disk onset blends from the sharp copy at .25..1.25 px. Clipped disk rejects outside taps and renormalizes. Snap colour sample to the actual texel before sampling jitter-adjusted D32, use actual snapped pixel distance for disk footprint reach, preserve sharp foreground, alpha and canonical HDR/D32. Legacy rings available with corrected depth alignment. No new passes, textures or history; additional per-pixel cost bounded by 24 extra depth/colour taps at large radius. CPU disk area/moment/ramp checks and native matched checker, independent repeat, isolated far highlight and sharp foreground captures authored, strict evidence updated. Native compilation, shader compiler, physical GPU and catalog NOT RUN.

Set `Prisma::MacroFocusSettings::bokehMode` to `macro::MacroBokehMode::LegacyRings`, `UniformDisk` or `AdaptiveDisk`. `PrismaStats::macroFocusBokehMode` and `macroFocusBokehTapLimit` report the encoded policy and upper bound, not measured per-pixel work. Current depth-aware gather is a bounded artistic far-defocus approximation, not physical aperture scattering or an upscaled/transparent-depth solution.

### Stage 19B8b12 — MACRO bokeh budget

Stage 19B8b12: resolution/quality-aware MACRO adaptive disk budget and precomputed aperture coordinates. Automatic default: High up to FHD 48 taps max, above FHD through UHD 24, above UHD 12; Medium up to FHD 24, above FHD 12. Small radius <=3 px uses 12 even sites, odd sites fade in at 3..6 px where admitted, rotated extra group 8..16 px where admitted. MaximumQuality override preserves 24/48 sampling at any extent, Economy caps at 12; explicit LegacyRings/UniformDisk stay 24. Static 48-point equal-area table shared numerically by C++ and shader, removing disk per-tap trig and radial sqrt. Reuses existing uniform lanes, passes, textures and history. Preserves native colour/depth pairing, foreground rejection and normalized weights. Stats report encoded maximum, not observed GPU samples or time. CPU policy/geometry tests and actual native matched economy/max checker fixture authored; optional AIVERSE_MACRO_BOKEH_BUDGET_REVIEW=1 adds real FHD and 4K captures. Fixed prior fixture's invalid Capture field reference. Source structure checked; native build, shader compilation, physical GPU and catalog NOT RUN.

Use `Prisma::MacroFocusSettings::bokehBudget = macro::MacroBokehBudget::Automatic` (default), `MaximumQuality` or `Economy`. Budget is deterministic from native pixel area and PRISMA quality; no timing feedback or measured speedup is claimed. Native lens radius is still in pixels, capped at 24. The 4K High upper bound drops from 48 to 24 non-centre taps, not from 48 to 24 measured milliseconds.

### Stage 19B8b13 — MACRO bokeh scoped GPU governor

Stage 19B8b13: opt-in MACRO lens Automatic bokeh now consumes fresh distinct scoped whole-view GPU timings through existing Prisma::acceptViewGpuTiming, with authored bokehTargetGpuMs default 16.67 (0 disables, positive clamped 4..50). Native extent/quality ceiling remains authoritative. Lower one step 48->24->12 after three consecutive samples above 115% target; raise one step after twelve below 80%, four accepted-sample cooldown after either transition. Deadband clears streaks, duplicate tokens do not advance, gaps/stale/invalid samples clear streaks and hold current cap; cold seed baselines existing sequence, no timing initially retains extent budget. Explicit maximum/economy/legacy/uniform bypass; fixed-focus and autofocus share only the CPU policy, not history. Per-view state commits only on successful gather, invalidated on skip/cut/resize/policy change, retired with view. Freshness requires nonzero completed fence at host readout within 8 completed-fence increments; not actual query submission age. No CPU timing fallback, nested queries, new shader uniforms or GPU allocations. CPU hysteresis/guard tests and actual native renderer integration with injected synthetic timing values on real fences authored. Stats distinguish extent ceiling, effective cap, fresh consumed whole-view timing and pressure limitation, not measured bokeh cost. Native build, shader compilation, physical GPU and catalog NOT RUN.

`Prisma::MacroFocusSettings::bokehTargetGpuMs = 16.67f` targets total scoped view GPU work, not the lens alone; `0.f` restores extent-only Automatic. Only already completed host-fed samples participate. After a successful pass, `macroFocusBokehCeiling`, `macroFocusBokehTapLimit`, `macroFocusBokehTimingAdaptive`, `macroFocusBokehTimingUsed`, `macroFocusBokehTimingLimited` and `macroFocusBokehGpuMs` describe actual encoded policy and the newly consumed sample, if any. Changes are discrete and hysteretic, not cross-faded between quality caps. Without fresh timing an existing reduction is held until valid recovery or reset.

### Stage 20A — material-specific microstructure

Stage 20A: material-family authoring defaults and real directional synthetic appearance. Nine explicit v1 presets (sand, stone, wood, brushedMetal, polishedMetal, glass, concrete, fabric, rust) expand into existing MaterialProfile geometry/appearance parameters, overridden by explicit authored fields. Smooth glass/polished metal default to Off; no transmission, metallic, roughness or other PBR override. Add Isotropic/FibresU/FibresV/BrushedU/BrushedV appearance patterns, 8x or 32x along the canonical metric chart axis, conservative shortest-axis footprint fade, stable seeds and unchanged legacy isotropic field. CPU, GLSL, MSL use identical power-of-two coordinate scaling; U6 keys.y low 8 bands, next 8 pattern, existing 48/112-byte ABI, analytic layout remains keys.w. Material equality/hash include pattern; receiver/temporal signatures consume the existing material hash. glTF extras and C++ material-library validators accept preset and appearance.pattern; actual normal/height/PBR admission remains. Wood gallery uses directed colour. This is colour morphology, not explicit fibres, pores, scratches, anisotropic BRDF, woven yarn geometry or glass micro-optics; Studio editor controls and those geometry/optical routes remain pending. CPU parser/preset/packing/coordinate/filter tests and native directional A/B/repeat/D32 oracle authored. Build, shader compiler, physical GPU and catalog NOT RUN.

```json
{"version":1,"preset":"wood","tileMetres":[0.30,0.15],
 "appearance":{"pattern":"fibresU","strength":0.55}}
```

| Preset | Existing geometric route | Appearance morphology |
|---|---|---|
| sand | Granular, packed faceted grains | Isotropic grain-local pigments |
| stone | Normal-derived height, cap 2 | Isotropic mineral-like colour field |
| wood | Normal-derived height, cap 2 | FibresU |
| brushedMetal | Colour only, cap 1 | BrushedU |
| polishedMetal / glass | Off | Existing PBR only |
| concrete / rust | Granular | Isotropic |
| fabric | Colour only, cap 1 | FibresV |

Explicit authored mode, metric scales, grain and appearance parameters override preset defaults. `tileMetres` remains required for enabled profiles. Preset dimensions are artistic starting values, not measured physical material constants. Orientation is along the existing canonical UV axes; arbitrary direction maps, geometry-specific fibres/pores/fractures, layered wetness/coating, and transmission/microfacet refinement are future work. MACRO1/2/3 remain common logical detail tiers, not material family names. No new mesh, persistent element, texture, UBO size or rendering pass.

### Stage 20B — analytical fibre segments

Stage 20B: bounded analytic fibre segments in existing MACRO3 geometry. Grain layoutVersion=5 aligns the major axis with metric chart U, 6 with V. Each is a seeded tapered upper-half ellipsoid with cell-contained footprint, authored length in min/maxDiameter, transverse aspect sampled [minAspect,min(.25,2*minAspect)] with valid minimum .02.. .25; max length <= cell, existing height envelope. New layouts skip facet clipping (3/4 only). Existing ray intersection yields actual depth/normal, standalone and normal-derived substrate composite, stable IDs/pigment, short-range directional visibility from the same shapes and existing 64/32 candidate caps. Coarse admission and footprint fade use transverse width, not length. Existing U6 keys.w and 48/112-byte ABI; no new geometry buffers, texture allocations, passes or ECS state. Wood preset now expands to Granular cap 3/layout 5 with normal-derived substrate; fabric remains colour-only pending weaving. Studio explicit layout 5/6 and appearance pattern editing exposed, typed native patch validation extended. Preset expansion/selection UI still pending. Reference explicit-point sampler retains its distinct historical surfaceId/64-bit namespace, adds aligned bounded morphology (not exact native point/depth parity). Authored CPU ray/shape/filter/anchor/secondary/ABI and native standalone/anchored U/V/repeat/local/portable STRATA evidence; Studio tests authored. This is finite fibre segments, not continuous curved fibres, bundles or woven topology. Native compilation, shader compiler, physical GPU and catalog NOT RUN.

```json
{"version":1,"preset":"wood","tileMetres":[0.30,0.15],
 "grain":{"layoutVersion":5,"cellMetres":0.0012,"minDiameter":0.0008,
 "maxDiameter":0.00114,"minAspect":0.1,"maxHeight":0.00009},
 "appearance":{"pattern":"fibresU"}}
```

In layouts 5/6, diameter fields mean **long-axis length**, not fibre width. Actual transverse width is length times the sampled aspect ratio. U/V are canonical authored metric chart directions. Switch both geometry layout and appearance pattern independently as needed. Continuous normal-derived substrate is retained with a compatible resident chart; legacy layouts 1–4 retain their original meaning. Existing source coverage and positive-ray depth bound remain; no new silhouettes outside the source triangle. No authored yarn crossings, bent or multi-cell fibres, directional BRDF, or new physics.

### Stage 20C — porous microstructure and snow foundations

Stage 20C: analytic porous rims in existing MACRO3 positive-depth geometry. Grain layoutVersion=7 subtracts a central elliptical cylinder (normalized radius .45) from the bounded upper ellipsoid. Exact ray interval subtraction selects the nearest solid piece for the primary ray and first solid piece for secondary light rays; inward wall normals are geometric, cavity floor remains original base or compatible substrate. This is negative relief relative to the raised rim, NOT depth behind the original mesh, holes through objects, free-form crack networks or arbitrary signed depth. Own-cell microshadow exclusion remains for surface hits; cavity floor can see rim occlusion, but full self-shadowing and multi-bounce cavity optics are not certified. Shape remains cell-contained with bounded height, existing 64/32 primary/secondary candidates, rim-width footprint/admission filtering and existing 48/112-byte GPU ABI. Explicit point/surfel reference cannot model cavities and falls back to aggregate instead of emitting a false solid. Added porousStone, porousConcrete, leather and snow, packedSnow, frost, ice presets; loose snow and frost are distinct granular proxy profiles, packed snow uses normal-derived relief, smooth ice defaults Off so PBR owns optics. Snow presets do not override base colour, roughness, transmission or scattering. Hexagonal plates/columns, six-arm dendrites, snowflake instances and snow optics are next stages, not delivered here. Studio shape layout 7 exposed. CPU interval/shape/normal/filter/ABI/parser and Studio tests plus native pore floor/rim, repeat, standalone/anchored, local, STRATA and loose snow aggregate fixtures authored. Full native compilation, shader compiler, physical GPU, Studio and catalog NOT RUN.

```json
{"version":1,"preset":"porousStone","tileMetres":[0.30,0.30]}
```

```json
{"version":1,"preset":"snow","tileMetres":[0.12,0.12]}
```

The new presets are optional authoring defaults; all metric values are illustrative starting points. Their optics remain in the existing PBR material. Snow/frost are not a new physics system, nor a renderer for airborne particles. The future crystal morphology should use the same deterministic, metric shape contract for surface crystals and, through a shared bounded evaluation interface, independent SpectraFX snowflake particles. Keep state/accumulation, melt and transport in genre-independent world/nature/terrain systems, not in presentation MACRO. Do not equate faceted aggregate proxies with sixfold crystalline morphology. Existing modes, presets and layout 1–6 retain their meanings.

### Stage 20D — crystal and snowflake microgeometry

Stage 20D: analytic hexagonal crystals and sixfold branched snowflakes. Layout 8 is a hexagonal prism, layout 9 is a central hexagonal prism plus six radial stems and twelve side branches (19 convex components). Exact clipped ray intervals choose the last exit for a primary ray or first entry for a light ray. Component chord is conservative for edge filtering, not integrated union coverage. Stable seeded lengths and a seeded material-chart rotation preserve sixfold symmetry within each flake. Shapes fit the existing bounded circular cell footprint and positive height envelope. Layouts 8/9 require minAspect=1; branch-width admission and fragment filtering avoid generating unresolved flakes. Shared normalized C++ shape contract is independent of scene/particle state; GLSL/MSL implement the same shapes and existing 64/32 primary/shadow candidate caps. Broad-phase slab rejection precedes piece clipping. No new mesh, GPU buffer, texture, pass or ABI. Explicit point/surfel reference falls back to aggregate for these non-ellipsoid shapes. Frost now uses hexagonal crystals; iceCrystals and snowflakes presets added, distinct from loose/packed snow and smooth ice. PBR optical parameters are unchanged. Studio layout 8/9 validation and explicit editing exposed. Airborne snowflakes, true volumetric ice optics, snow accumulation, and physically simulated crystal growth are not implemented. Authored CPU interval, symmetry, branch-gap, orientation, shadow, anchor, ABI, preset and Studio tests plus native hex/flake depth-gap, repeat, standalone/anchored/local/STRATA fixtures; full native build, shader compiler, physical GPU and catalog NOT RUN.

```json
{"version":1,"preset":"snowflakes","tileMetres":[0.12,0.12]}
```

```json
{"version":1,"preset":"iceCrystals","tileMetres":[0.12,0.12]}
```

Layout 8 uses the normalized regular hexagonal footprint (apothem 0.8), thickness from the existing maxHeight. Layout 9 uses the same hexagonal family for a central hub (apothem 0.20), stems and paired branches; the two seeded length parameters are shared by all six arms, preserving symmetry rather than independently perturbing each arm. The normalized shape coordinate convention is xy within unit radius and z in [0,1]. Existing diameter/cell values describe physical size, not screen pixels. At most 19 convex pieces are clipped per admitted crystal candidate, after a common slab broad phase; existing 64/32 candidate limits are not timing guarantees. Intersections retain the source triangle coverage and ordinary PBR integration. Use `snow` for aggregate granules, `packedSnow` for compact height relief, `frost` for small hex crystals, `iceCrystals` for larger plates/columns, `snowflakes` for settled branched crystals, and `ice` for base optical material. The grain profile's minAspect must equal 1 for 8/9 so that metric sixfold symmetry is not silently distorted. Shape lengths and sizes are illustrative artistic defaults, not measured snow crystal growth laws.

`MacroCrystal.h` defines a reusable normalized ray-shape contract without ECS or particle state. A future SpectraFX adapter must supply per-particle orientation, size, thickness, seed and coverage policy. The present feature does not render airborne snowflakes or provide transmission/subsurface scattering or accumulation/melt simulation.

### Stage 20E — optical microfacet refinement

Stage 20E: independent optical microstructure for opaque PBR MACRO materials. AppearanceProfile adds roughnessVariation and anisotropy, each 0..1 and default 0. Packed into the formerly unused high two bytes of U6 keys.y; low band/pattern bytes, tier/layout and 48/112-byte ABI unchanged. Optical-only materials can select the existing appearance route even at zero albedo strength. Coherent metric, independently salted, single-band roughness field uses the authored firstScaleMetres and pattern axis scaling; signed variation is bounded by symmetric headroom around the existing roughness in [.045,1], then the original specular anti-aliasing runs. Anisotropic GGX direct-sun lobe with bounded alpha axes and height-correlated Smith masking smoothly blended from the legacy masking as strength increases; transformed UV axis reconstructed from source position/UV derivatives and projected onto final shading normal. Brushed/Fibres V chooses V, other patterns U. Optical fields fade with the existing conservative physical footprint, retain source derivatives and widen the field footprint for analytic hits. Directional appearance is not an explicit cut scratch or normal perturbation, and does not change depth. Local-light/environment BRDFs remain isotropic; they receive the refined scalar roughness. No added specular lobe, new mesh, texture, pass or GPU buffer. Existing F0, PBR ownership and depth admission remain. Defaults set in brushedMetal, wood and fabric; smooth glass/polished metal/ice stay unchanged. Parser, native library and Studio explicit fields updated; material hash/equality include optics. CPU, source/shader, native optical-only U/V, no-sun, roughness, depth, composite and STRATA checks authored. Full engine, shader compilation, physical GPU and catalog NOT RUN.

```json
{"version":1,"preset":"brushedMetal","tileMetres":[0.20,0.20],
 "appearance":{"strength":0,"pattern":"brushedU","firstScaleMetres":0.00008,
 "roughnessVariation":0.45,"anisotropy":0.8}}
```

The base metallic-roughness material still owns albedo, metallic, Fresnel and roughness. MACRO adds a resolved, achromatic spatial variation to that roughness; the brush pattern stretches its correlations along the material UV axis rather than along screen pixels. Both optical controls are independent of colour strength. Positive values are quantized to UNORM8; values below half a step encode zero. No optical detail is drawn when the band cannot be resolved. The direct-sun GGX distribution narrows along the pattern axis and widens across it, with bounded roughness axes. The legacy direct specular term is replaced, not added twice. The direct lobe transitions continuously from legacy masking toward correlated Smith masking; physical energy conservation for a complete anisotropic BRDF/IBL is not certified. Local lights and indirect illumination are still isotropic. The new implementation has no carved scratches, independent scratch depth, transmission, snow multiple scattering or new environment convolution. The existing rigid opaque normal-map admission and unsupported-path fallback remain authoritative.

### Stage 20F — resolved dielectric micro-optics

Stage 20F: resolved dielectric micro-optics on the existing opaque MACRO PBR path. AppearanceProfile adds dielectricIor (0 legacy, 1..2.5 authored) and diffuseCoupling (0..1), packed into U6 keys.z bits 8..15 and 16..23; tier remains low 8, reserved top byte stays zero, 48/112-byte ABI unchanged. IOR is quantized to 255 valid codes with 0 disabled. Micro-optics-only materials admit the existing appearance path at zero albedo/roughness/anisotropy strength. Conservative source or widened analytic-hit metric footprint fades the correction to the original PBR at unresolved scales. Dielectric F0 uses ((IOR-1)/(IOR+1))^2; exact unpolarized air-to-dielectric Fresnel corrects the existing direct-sun Schlick lobe only for the dielectric fraction. Existing ambient/local-light/SSR approximations use the adjusted scalar F0 where already supported by admission, not a new BRDF or new capture. Optional diffuse coupling multiplies existing direct diffuse by a bounded incident/exit interface transmission factor, bypassing the authored thin-sheet and legacy SSS paths. No added light or volumetric scattering, no background read or transparent refraction, no depth/normal/alpha change. Shared CPU two-medium Snell/Fresnel/TIR and Beer-Lambert reference utilities are available for a future optical transport route; they are not yet a transparent renderer. Snow, packedSnow, frost, iceCrystals and snowflakes opt into illustrative ice IOR 1.31 and bounded coupling; frostedGlass is a new explicit opaque surface proxy with IOR 1.50 and micro-roughness. Existing glass/ice/polishedMetal Off defaults preserved; transparent and incompatible SSS/graph paths remain original PBR. Native parser/Studio fields, hashing, CPU/source/native fixtures and strict evidence updated. Full engine, shader compiler, physical GPU and catalog NOT RUN.

```json
{"version":1,"preset":"iceCrystals","tileMetres":[0.12,0.12],
 "appearance":{"dielectricIor":1.31,"diffuseCoupling":0.65}}
```

`dielectricIor=0` keeps the legacy dielectric normal-incidence reflectance 0.04; a positive value in [1,2.5] is a local resolved microstructure interface, NOT an intrinsic far-LOD optical replacement. `diffuseCoupling` is a fractional attenuation of the original direct diffuse term, not diffuse transmission into the scene. The correction fades over footprint/firstScaleMetres 0.125..0.5. Fully metallic materials retain their metallic reflectance and have no diffuse term. IOR does not introduce scene-color refraction or a transparent route. The existing MACRO admission still requires a compatible normal-mapped opaque PBR material and excludes conflicting passes. Smooth ice/glass remain ordinary PBR; use `frostedGlass` only for an explicitly opaque approximation. The reference `MacroMicroOptics.h` provides two-medium interface and absorption primitives for future bounded transmission/volume integration. No physical snow BSSRDF, full energy-conservation certification, refraction through multiple surfaces, or anisotropic IBL claim is made.

### Stage 20F2 — dielectric slab transmission

Stage 20F2: opt-in single-layer dielectric slab transmission for ordinary alpha-blended HDR PBR models. Independent TransmissionProfile strength, IOR, metric thickness and RGB absorption coefficients; bounded parallel-interface Snell displacement, exact unpolarized Fresnel at entry and exit, first-pass Beer-Lambert transmission and existing approximate GGX/environment/local reflection. No energy added by omitted internal reflections. Reuses Renderer3D's existing opaque HDR/color-depth snapshot and depth-restoring blit; may trigger that capture/blit and its size-cache allocations when no other consumer requested them. Separate phase-2 shader key and 32-byte U6 packet; opaque MACRO1/2/3 48/112-byte ABI, depth output and GPU ICB remain unchanged. Single-sided rigid normal-mapped nonmetallic AlphaMode::Blend, with ordinary alpha as coverage and no transparent depth-after flag. Original sorted blend/depth test retained; same-pixel opaque depth and color checked against virtual exit, 32-pixel displacement clamp, one distorted and one undistorted fallback at most, legacy PBR on failure. Current-view capture readiness reset on entry and after phase 2; no attachment feedback. Excludes low quality, non-HDR, loaded main attachments, mirrors, conflicting forward SSR/RT, local MACRO tile replacement, environment/SSS/graph/VT/dynamic GI and unsupported draw routes; no automatic transparency or shadow flag mutation. clearGlassSlab and clearIceSlab presets plus typed Studio fields. Only the opaque background is refracted, not other translucent layers, and no offscreen/world ray march, caustics, spectral dispersion, true closed-mesh thickness, or volume scattering. CPU reference, parser, source shader, native HDR color-boundary/absorption/depth/repeat/fallback and Studio fixtures authored; full native build, shader compilation, physical GPU and catalog NOT RUN.

Example `aiverseMacro` block for a thin glass pane (metres and inverse metres):

```json
{"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],
 "transmission":{"strength":1,"ior":1.5,"thicknessMetres":0.008,
 "absorptionR":12,"absorptionG":2,"absorptionB":1}}
```

Set the owning material to ordinary Alpha Blend (not additive), nonmetallic PBR, single-sided, compatible normal map, geometric alpha coverage 1 for a fully covered sheet. Do not set the separate transparent/depth-after flag. Disable ordinary opaque shadow casting if inappropriate for glass. The preset does not silently alter these PBR flags. `clearIceSlab` uses IOR 1.31 and illustrative thickness .02 m; the old `glass`, `ice` and `frostedGlass` meanings remain unchanged. Strength 0 disables the route. IOR [1,2.5], thickness [0,1] m, RGB absorption [0,10000] m^-1; enabled slabs require normal mode and maxDetail 1. The uniform packet belongs solely to phase 2, separate from the opaque material ABI. Alpha still describes coverage, not physical transmission.

For incident cosine ci and transmitted cosine ct, the authored slab path is thickness/ct, the transmitted fraction is (1-F)^2 exp(-sigma*path) per channel, and the lateral offset is the refracted exit position minus the unrefracted exit position. Internal reflected bounces are omitted. Only the displaced opaque background sample is used; test its depth against the virtual exit and cap shift at 32 native pixels, then try the undistorted sample or keep ordinary PBR. At most one existing opaque snapshot and blit per view, not per sheet. The snapshot does not contain transparent layers or off-screen geometry; sorted alpha composition is not physical multi-layer refraction. This is the first live single-slab approximation, not an arbitrary solid glass or snow volume renderer. `macroSlabDraws()` reports encoded phase-2 slab draws, not successful fragment samples or measured cost.

### Stage 20G — independent surface coatings

Stage 20G: one independent effective opaque surface coating (wet, dust, rust, snow). CoatingProfile separates kind, nominal coverage, optical thickness in metres and patch scale in metres from substrate geometry and appearance. Existing U6 48/112-byte ABI retained: keys.z high byte kind; keys.w low byte existing analytic layout, high bytes UNORM8 coverage, square-root-coded thickness 0..0.05 m, log2-coded scale 2^-16..1 m. Local geometry/shadow kernels mask the layout byte; coating reads the original packet. Legacy disabled packet and hash retained. Stable independently salted canonical source-chart field modulates coverage; footprint/scale fade 0.125..0.5 resolves to nominal coverage instead of removing the layer. Invalid chart precision retains nominal coverage. Coating-only route remains admitted at unresolved distances. Optical weight is coverage*(1-exp(-thickness*illustrative extinction)); fixed type-specific effective linear color/roughness/metal response blends with existing material, and suppresses substrate anisotropy/IOR coupling in proportion to coverage weight. Wet darkens dielectric base and reduces roughness without changing metal fraction; dust/rust/snow blend toward nonmetallic targets. Source-chart mask stays fixed as analytic hit UV changes; no new depth, normal, alpha, mesh, GPU buffer, texture, pass or material permutation. This is a one-coating effective PBR approximation, not a physical layered BSDF, added snow geometry, snow mass/accumulation, transparent dust layer, or arbitrary stack; active slab transmission plus active coating is rejected. Existing opaque/normal-map/conflicting-pass admission still applies. CPU, parser, packing/hash, source, native coating HDR/D32/automatic mean/composite/local/STRATA, Studio and strict evidence fixtures authored. Full build, shader compilation, physical GPU and catalog NOT RUN.

```json
{"version":1,"preset":"wood","tileMetres":[0.30,0.15],
 "coating":{"kind":"snow","coverage":0.65,"thicknessMetres":0.005,"scaleMetres":0.01}}
```

Coating kinds: `none`, `wet`, `dust`, `rust`, `snow`. Coverage 0..1 is a nominal area weight, not measured physical area or snow mass; zero coverage/thickness or kind none disables the route. Thickness is optical hiding power only (0..0.05 m); it does not raise source depth. The mask scale is independent from appearance.firstScaleMetres and grain diameter. At coarse footprints the layer retains its nominal coverage. Extinction constants and effective linear color/roughness targets are illustrative artistic defaults, not measured material spectra. Wet remains an approximate damp surface, not a water volume or thin-film interference model. A coating cannot be combined with active slab transmission in this version. Geometry remains owned by the substrate. To render actual snow height, flakes, coating displacement or stacked material layers, a later validated geometry/optical contract and independent world-state owner are required.

### Stage 20H1 — airborne analytical crystals in SpectraFX

The existing SpectraFX GPU-emitter renderer now accepts `appearance.shape`: `billboard` (legacy/default), `hexCrystal` or `snowflake`. `radius` is the world-space circumscribed radius in metres; `crystalThicknessRatio` is full thickness divided by radius (0.01..1, default 0.10); `crystalNormal` is a nonzero finite world-space normal (default [0,0,1]). The same shared 1/19-piece normalized crystal clipping shader is used by surface MACRO (seeded cell variation) and SpectraFX (fixed midpoint variation). No per-particle mesh, texture, state buffer or simulation duplicate. The optional program shares the existing instanced quad and GPU/CPU-twin position texture; direct, alpha-sorted and compacted paths keep their existing index mapping. Heterogeneous shape/active crystal settings cannot share one homogeneous GPU arena. Ordinary billboard shader and 128-byte U0 are unchanged; crystal-only U0 is 208 bytes. Call `renderer.prepareAppearance(appearance)` during resource-safe admission for direct native use; existing HybridEmitter/shared-arena calls do so automatically.

Each vertex projects the eight corners of the conservative oriented box and draws a clipped screen rectangle. Each resolved fragment reconstructs a ray from the current inverse VP, traces the exact normalized prism union, and outputs the nearest intersection depth against existing scene depth. No depth write (existing sorted alpha/additive presentation), no physical ice refraction/scattering, no actual particle collision shape or accumulation. Screen radius 5..24 pixels (smaller projected half-axis) smoothly blends the cheap area-weighted disc with resolved geometry; unresolved fragments skip the analytic intersection. Coarse/transition depth is approximate; the far disc's opacity weights are artistic, not exact projected area. Fixed world orientation and midpoint arm/branch lengths are identical under CPU-twin packing and GPU sort; per-particle seed/generation, spin/tumble, edge coverage AA and physical optics are future work. Eye-plane-crossing bounding boxes are conservatively rejected; extreme-coordinate and invalid/invertible-view handling are fail-closed; no performance claim. The sample `examples/spectrafx/crystals/snowflake.gpu.json` can be placed at a project's `fx/gpu/snowflake.gpu.json`. Explicit separately authored CPU-effect fallback keeps its own appearance; CPU twin uses the same crystal shader.

Authored CPU/parser/source tests and a real Metal RHI image oracle (shared CPU silhouette away from edges, hex/flake difference, CPU-twin parity, scene depth crossing, coarse visibility and repeat). Full engine build, shader compilation, physical Metal/Vulkan, Studio authoring, visual and performance acceptance NOT RUN. See `docs/handoffs/macro-stage20h1-crystal-particles-2026-12-01.md`.

### Stage 20H2 — stable crystal birth identity, 3D tumble and edge coverage

Opt-in `appearance.crystalVariation` [0,1] and `crystalTumbleTurns` [0,8] (nominal turns per normalized lifetime, not angular velocity in seconds) seed each crystal's arm/branch lengths, initial orientation, world-space tumble axis, direction and rate from its exact 32-bit batch-local birth ID and `crystalSeed` (0..16777215). Defaults are zero variation and zero turns, seed 1. `crystalEdgeAA` (default false) enables deterministic four-ray 2x2 subpixel analytic coverage; the nearest covered sample supplies depth, not four separate hardware depth tests. At <=5 projected radius pixels, zero shape intersections are performed, with or without AA. No additional mesh, simulation shader, position-buffer ABI change or GPU readback.

Only animated/varied crystal emitters allocate one nearest, linear RGBA8 identity texture: 4 bytes per padded slot, at most 256 KiB for 65,536 slots. A new accepted live-slot write advances a batch-local uint32 serial, zero reserved; wrap/reinit can reuse IDs (not an ECS handle). GPU alpha sorting and compaction resolve the same original texel address for positions and IDs. CPU twin packs the ID with its original slot's position through the same order map; checked ordered texture uploads preserve successive camera draws in the same frame. GPU publishes dirty identity only with accepted storage writes and evolution dispatch. Incomplete publication rejects animated drawing; GPU slot-write retries retain their pending ranges and index map, CPU twin rolls back candidate evolution on checked upload failure. Requires checked texture uploads and, for GPU birth writes, checked ordered storage uploads. The legacy GPU compute and ordinary billboard shaders/128-byte U0 are unchanged; crystal-only U0 is now 224 bytes and uses optional tex2. Static crystal/AA-only configurations allocate no birth texture. CPU twin additionally retains CPU-side packed identity and pre-reserved rollback arrays; GPU path retains a CPU ID array and uploads its full padded image when dirty. No measured performance budget.

The updated `examples/spectrafx/crystals/snowflake.gpu.json` enables variation .9, 2.5 nominal turns per lifetime, seed 42 and four-ray AA. Authors can disable AA for dense effects. Existing GPU-emitter JSON v1 and shared-pool admission validate the new fields; typed Studio controls remain pending. Still unlit alpha/additive presentation, not physical ice scattering, rigid-body dynamics, accumulation, or exact per-sample occlusion.

Verification: standalone Clang C++17 compiled the exact repository `SpectraFxCrystalIdentity.h` (blob c2baad5db021a78521861586d5ece94cd9c20ce1) with strict warnings; 1,000,000 sequential and mixed ID round trips, deterministic range/hash and wrap checks PASS. 18 source/JSON checks PASS. Authored `spectrafx_contract` and `spectrafx_metal_rhi` regressions for variation, birth recycling, sorting, same-frame CPU-twin opposite-view repacks, silhouette tumble and AA/LOD. Full engine compile, CTest, shader compilation, physical Metal/Vulkan, Studio, catalog, visual and performance acceptance NOT RUN. See `docs/handoffs/macro-stage20h2-crystal-identity-2026-12-01.md`.

### Stage 20I1 — PHYSIS authoritative snow columns and terrain/MACRO adapters

Native opt-in: `physis::InstallOptions::enableSnowpack=true`, with `SnowpackConfig` rates in integer mm/hour (snowfall SWE at normalized intensity 1, melt SWE per positive Celsius degree, geometrical compaction depth, mobile SWE drift), density in permille relative to water, wind thresholds in m/s. Native install binds the actual Simulation tick rate; standalone World users call `initializeSnowpack(world,config)` before the first tick and use the existing PHYSIS advance path once per committed tick. A map opts in via `physis.snowpack` with explicit `topology:"plane"`:

```json
{"topology":"plane","snowfallMmPerHour":8,"meltMmPerHourPerC":2,
 "compactMmPerHour":1,"driftMmPerHour":15,"freshDensityPermille":120,
 "packedDensityPermille":600,"windStartMps":5,"windFullMps":20}
```

`Surface::snowpack` remains the single authoritative SWE value. Optional `SnowpackLayer` stores physical depth, four rational sub-quantum rate carries, accepted/rejected snowfall, actual melt SWE, completed layer tick. Separate version-1 component/resource schemas are registered only when enabled; the existing Surface codec and default manifest stay unchanged. Restore validator checks configured tick rate/parameters, layer ownership, depth/mass/carry/tick consistency. The old per-material accumulation/melt rates are replaced only in the opt-in model; material freezing point, legacy wetness/ice and atmosphere remain. Local mass ledger is exact in Q47.16: after = before + accepted snowfall - melted SWE; wind redistributes that mass between equal-area cells, using the dominant local atmospheric wind component, cold/density mobility and one cardinal outgoing edge per donor. No same-tick cascading; inactive/destroyed/boundary edges closed. Deterministic row-major capacity contention; maximum 10 m SWE/cell, 262,144 cells; transient per-grid work is allocated for the serial snow pass. Compaction changes depth without adding/removing SWE. This is a bounded degree-day and density proxy, not a thermodynamic or avalanche solver. No local wind-zone/shelter gust, slope/footstep/vehicle compaction, sublimation or NEREID water-body modification; melt is tick-stamped input available to a later water-owner adapter.

`physis::snowSurfaceAt` returns committed SWE, physical depth, density and current-tick melt, distinguishing stale dormant layers. `terraweave::sampleSnowTerrainSurface` composes actual owner-provided substrate height (signed cm) + depth (Fixed m); no write to soil/terrain, no replacement of authored height, no automatic mesh/collider update. `render::macro::applySnowpackCoating` copies an explicitly active authored compatible material and replaces its single optical layer with a snow coating when present; defaults full nominal coverage at 2 cm physical depth, patch scale 5 cm, optical thickness capped at 5 cm, zero snow restores immutable authored base. Does not enable Off or change active slab transmission; no physical snow depth is written into MACRO displacement. Host must explicitly consume the adapters; live terrain mesh/collider/renderer material publication and per-surface masks remain pending. The native adapter is planar-only (planet maps rejected); pure column/transfer policy is coordinate-neutral but unequal-area planet flux and seam/body-aware topology require the next integration. No render time, particle count or camera-dependent physics.

Verification: exact repository Fixed.h, PhysisSnowpack.h and retained standalone oracle compiled in Linux Clang C++20 with warnings-as-errors and UBSan, both native and portable Fixed multiplication PASS. One simulated hour at 20/60 Hz identical (SWE raw 524, depth raw 4367); 160,000 random column updates per variant, exact integer mass conservation. 15 source/identity checks PASS. Authored native `physis_snowpack` fixture for ECS COW/replay, save/load validation, closed streaming, parser and read-only adapters; full engine/CMake CTest, native Mac, Studio, catalog, geometry/visual acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i1-2026-12-01.md`.

### Stage 20I2 — canonical planetary snow columns

Planetary hosts explicitly install `physis::installPlanetSnowpack` (`engine/world/PhysisPlanetSnowIntegration.h`) with immutable sparse `PlanetSnowSeed` coverage (body ID, face, x, y), a canonical Surface provider and a deterministic weather provider. Native scheduling uses the Simulation tick rate and completed tick. `initializePlanetSnowpack` / `advancePlanetSnowpack` are also available at serialized World barriers. No automatic map opt-in; the old planar map snowpack block continues to reject planet maps. Existing planar PHYSIS and its save schema are unchanged. `readMappedPlanetSnowWeather` can consume a committed, active PHYSIS atmosphere cell explicitly associated with the requested planet site by its host; the host supplies body-local 3D wind. No automatic XZ projection, new atmosphere solver or implicit body association.

`PlanetSnowCell` owns exact integer water-equivalent volume and geometric bulk volume, in units of cm² × Q47.16 metres (one unit = 1/(10000 × 65536) m³). Area comes from two canonical CubeSphere reference-shell chord triangles, vertices quantized to mm and area rounded to cm². It is an approximate reference footprint, not exact curved or terrain-slope area; stable under terrain edits. Bounded coverage: 1..4096 sparse cells, reference radius <=1500 simulation metres, positive area <=100000000000 cm² per cell, total <=1000000000000 cm², 10 m SWE capacity. Existing local snow rate/temperature/density policies and rational carries operate on exact volumes, retaining incoming fractions smaller than one SWE depth quantum. Bulk compaction changes volume/height, not mass. Portable overflow-safe proportional transfer and exact water ledger (after = before + accepted - melted); one frozen donor budget and deterministic ordering; canonical cardinal seam neighbors and body-local tangent wind, no cross-body transfer or same-tick cascading. Missing sparse cells are closed. Bulk is normalized to authored density bounds after transport; exact mass conservation is for the quantized water volume, not bulk or analytic sphere area.

Separate opt-in component/resource schemas `physis.planet_snow_cell` / `physis.planet_snowpack_state` v1 persist columns, rates, coverage and tick. Staged load validates authored keys, config, reference radius/resolution/area and bounds; scheduler rejects mismatched completed ticks. A rejected snow batch publishes no snow writes (not a rollback of unrelated earlier systems). World staging/copy, transient planning arrays and sparse lookup require performance profiling. `samplePlanetSnowpack` exposes committed rounded SWE/depth, exact water/melt volume and radial snow top at the cell centre. `terraweave::samplePlanetSnowTerrain` samples the existing canonical ground at a supplied grounded point in the same body/cell and adds snow along radial up. MACRO's existing `applySnowpackCoating` consumes the returned snow sample without becoming simulation authority. Terrain corners/colliders remain unchanged. No live geometry/collision update, seam-blended mesh, automatic Studio authoring, contact compaction or NEREID meltwater delivery yet.

Verification: exact area kernel and standalone oracle Git blobs built with Linux Clang C++20, warnings-as-errors and UBSan, default and portable Fixed multiplication PASS. Each variant: 100000 full-width proportional transfer comparisons to a 128-bit reference, 160000 randomized unequal-area columns with exact water conservation, sub-quantum melt, compaction, 20/60 Hz hour parity (water=646913108, bulk=5390942567). 15 source/identity checks PASS, legacy planar core files unchanged. Native `physis_planet_snowpack` fixture authored for all six faces, reciprocal seams, unequal area, two bodies, stale/wrong-site weather rejection, no cascade, radial sampling, edited substrate, COW/replay/save/restore; full engine/CMake CTest, native topology fixture, Metal/Vulkan, Studio, catalog, geometry/visual/performance acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i2-2026-12-01.md` / `docs/handoffs/macro-stage20i2-planet-snow-2026-12-01.md`.

### Stage 20I3 — dynamic planar and planetary snow-top publication

PHYSIS remains the only snow authority. No snowfall/rate/SWE/planet volume schema or canonical Earthworks/Surface mutation was added. `TerraWeaveSnowLattice.h` is a standalone centimetre-depth, Q16 cell-centre bilinear sampler with zero outside coverage. `freezeSnowHeightField` captures validated committed PHYSIS physical depth (not SWE or optical thickness), including dormant depth, into a compact immutable grid. `SnowTerrainBinding::reconcile` compares quantized content (not camera, wall time or tick alone); unchanged geometry skips reuploads. Changed row runs include the full interpolation halo; changed topology, restore-force or >4096 runs conservatively invalidate all resident tiles.

Opt-in native host: pass a persistent `SnowTerrainBinding*` and a long-lived reader-exclusion proof to `publishNativeTerraWeaveFrame` / Auto. `TerrainMutationCoordinator::setHeightOverlay` queues only affected resident tiles after initial activation, then `composeTerrainHeightOverlay` adds offsets to the existing full-resolution substrate patch and recreates its matching visible and SpatialWorld triangle geometry, preserving soil revision. A separate monotonic surface epoch tags dirty notifications, collision and existing GI/Box3D listeners. Derived collision publication uses the existing checked SpatialWorld copy/commit path; GPU replacements require the existing real idle barrier. No readers/steps/draws during partially published batches, and downstream Box3D/GI owners must independently confirm readiness. Existing NavMesh source samples the same frozen height offset at column centres (not exact triangle contacts). Existing adaptive visual LOD is disabled while this full-height owner is active; a cut/cavern owner cannot be combined implicitly. Zero snow restores exact substrate heights, not the disabled/adaptive mode. No automatic foliage/grass/Horizon snow geometry or dynamic MACRO material publication. Native caller must explicitly install/use this path; the default driver is unchanged.

Planet: `freezePlanetSnowSurface` derives a separate immutable Surface from the committed sparse PHYSIS planet columns and current substrate. Each canonical CubeSphere corner averages the incident cell depths (zero for unregistered cells); all 2/3 seam aliases get the same 1/16m radial offset. The derived mesh is geometric smoothing, not exact mass-volume reconstruction. Source Surface and its corners remain untouched; topology tables shared, identical offsets + substrate reuse geometry identity, complete melt returns the original substrate pointer. Copy bounded to 8,000,000 source corners. `GameView::bindPlanetSnowSurface` uses existing height/chunk invalidation and retains the bound snapshot through ordinary draw sync; stale substrate/failed publication quarantines drawing. Changed bodies require coarse corner terrain (no independently synthesized/authored detail or cave cuts). Collision uses the host's EXISTING body-local `PlanetTerrainCollision` publishers via `PlanetSnowTerrainPublication` with monotonic owner epoch and complete pin sets (including previously snowy bodies on melt). Exclusive readers must stay stopped until ready; per-owner publication reuses existing transactional creation, multi-body/render failures are retry/quarantine, not global rollback. GameCore movement, authoritative terrain queries and soil are unchanged; coarse LOD and vegetation are not contact-exact. No implicit weather/host setup or second overlapping physics scene.

Verification: exact standalone lattice header and retained oracle compiled on Linux Clang and GCC C++20 with warnings-as-errors and UBSan. Each PASS: 400000 randomized points, 90349 changed points covered by dirty halo, negative seams, melt, extreme extents, fragmentation. Total 800000 samples. 20 source/identity checks PASS; PHYSIS and canonical Surface source files absent from diff. Native mock-RHI/SpatialWorld regression added to `terraweave_review_fixes`, corner seam/melt fixture added to `physis_planet_snowpack`, optional real Box3D raycast/retry fixture `terraweave_planet_snow_collision` authored (renderer callback is a test oracle only). Full engine build, CMake CTest, actual Mac/Metal/Vulkan/Box3D/GameView/Studio, skill catalog and live visual/performance acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i3-2026-12-01.md`. Next: pressure/contact-driven compaction and footprints, live snow materials/vegetation/LOD, NEREID meltwater delivery.

### Stage 20I4 — pressure contacts and sparse fine snow imprints

PHYSIS still owns the water-equivalent mass; snow contact changes geometric bulk/depth only. Opt-in native host calls `installPlanarSnowContacts` or `installPlanetSnowContacts` after existing snow/climate and actual contact producers, before persistence seals; explicit standalone initialize/advance APIs are also available. One shared `SnowLoadContact` ECS input per preallocated sample entity, with canonical snow-column Entity generation, local sub-bin u/v, completed tick, actual normal load in mN, covered area in cm² and active flag. No automatic contacts from actor Transform, camera, wheel visuals or particles. The producer owns real support/contact geometry, distributes load among feet/wheels/pads and splits footprints at coarse-cell/planet chart boundaries. `locatePlanarSnowContact` and `locatePlanetSnowContact` map actual supplied positions, the planet path also requires expected stable body ID. `rasterizeSnowContactRectangle` resolves a bounded half-open Q16 local rectangle to <=256 occupied bins, quantizes covered area to cm² and preserves its integer normal load exactly via prefix differences. `publishSnowContactSamples` writes existing sample slots and disables unused ones. Repeated real contacts form tracks; no guessed path across an airborne gap. Arbitrary rotated/mesh contact rasterization and automatic physics producers are not included.

`SnowContactConfig`: default 64 subdivisions per side (2..1024, sparse), yield 5 kPa, full response 120 kPa, indentation rate 150 mm/s, cap 250 mm, fillPermille 1000; native fixed tick rate bound to snow owner. These are authored response coefficients, not a measured constitutive snow model. Pressure = normalLoadMilliN * 10 / coveredAreaCm2 in Pa, scaled by fraction of bin covered. Multiple same-bin samples combine loads once per tick with capped covered area (approximate union for overlap). Sub-bin integer areas partition each parent area exactly; planet uses uniform parametric subareas of the existing approximate reference footprint. Limits: 4096 sample entities, 32768 sparse track records, 4096 touched parent columns, parent area <=1e11 cm² with >=1 cm² per bin. No dense per-cell fine allocation. The fixed-point indentation kernel retains fractional rate carries and caps bulk loss by existing packed-density floor; actual SWE/water volume is unchanged. Planet writes exact existing AreaSnowColumn.bulk only; plane writes ceil Q16 SnowpackLayer.depth and persists a bounded fractional geometric-loss remainder (not a second water ledger). Climate still operates on rounded planar depth; exact conservation is water mass, not a full physical fine-volume reconstruction. Local shape recovery uses actual accepted fresh snowfall, clamps on shrinking/fully melted snow and does not restore physical bulk. Inactive planar chunks retain their traces without new contact compaction. Stale input ignored; future/bad current samples reject the batch; stable sorted planning and staged World publication. No automatic eviction at caps.

Separate opt-in schemas `physis.snow_load_contact` / `physis.snow_contact_state` v1 serialize bounded track/remainder state, configuration and tick; staged load validates owner identity, sites and area bounds. Existing PHYSIS climate/plane/planet snow schemas are unchanged when disabled. Planar immutable `SnowHeightField` now captures same-tick sparse fine residual. Global cell-centre bilinear interpolation across negative coordinates, climate and tile boundaries, approximate area-weighted mean correction (coarse depth already includes compaction) and nonnegative clamp. Fine and mean changes/removals enter existing dirty halos even when coarse centimetre samples are unchanged. Existing mesh/SpatialWorld collision publication consumes identical offset samples; actual track visibility/contact resolution depends on terrain tessellation (not automatic adaptive subdivision). Planet exact bulk compaction reaches existing coarse snow-top geometry; `samplePlanetSnowTrackRelief` exposes fine residual inside canonical cell with a zero-at-edge taper. Fine planetary mesh/collision and continuous across-face footprint reconstruction are still pending. IMPRINT gameplay traces remain a separate mechanic, no duplicate snow authority.

Verification: exact standalone pressure kernel, sparse track lattice and retained oracle compiled on Linux Clang C++20 with UBSan and GCC C++20/portable Fixed multiply with UBSan, warnings-as-errors. Both PASS with identical output: 20/60 Hz indentation=9830 Q16 raw, 100000 randomized bounded bulk updates (94497 compacted), unchanged SWE, 400000 relief samples (201115 changed covered by dirty halo) per variant. 19 source/identity checks PASS; canonical snow/Surface files unchanged. Native `physis_snow_contacts` and extended `terraweave_review_fixes` fixtures authored for ECS sample/rectangle, replay/save, stale/future guard, fill/melt, same-body planet compaction and actual mock-RHI/SpatialWorld fine-only invalidation. Full engine/CMake CTest, real native contacts/Box3D, GPU, Studio, catalog, visual/performance acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i4-2026-12-01.md` / `docs/handoffs/macro-stage20i4-snow-contacts-2026-12-01.md`.

### Stage 20I5A — native contact loads, snow materials and grass burial

Opt-in single-authority `engine/physics/PhysisSnowBox3D.h` reads real touching Box3D manifolds after the existing Scene step and before collider replacement. It uses `totalNormalImpulse` across substeps, projects the ground-to-body normal onto local up, quantizes impulse once and combines points into canonical snow bins. Explicit live ground-owner filter, scene and climate/contact tick guards, awake dynamic sources, sensor and unsupported normal rejection. Native handles stay outside ECS. The host supplies per-source effective contact area; integer allocation distributes it once across occupied bins by load with capacity bounds and reports actual versus requested area. No measured pressure footprint, no cached sleeping impulse, no inferred gait or automatic native installation. Planar and expected-body planetary site resolvers use existing PHYSIS columns; motor proxies can submit an explicitly supplied normal load only from their actual grounded state. Record quantized samples for replay; do not treat float physics as deterministic lockstep. Publish through existing persistent SnowLoadContact slots before compaction.

The planar native SnowTerrainBinding now enables snow optics and grass burial using the same immutable height offset. TerrainPatch retains optional centimetre depths at its existing physical vertices; classify each original triangle into six buckets (0..5 cm), emit it once into a bounded material group. Compatible active normal-mapped opaque MACRO materials use shared `applySnowDepthCoating` on a copy of the authored profile; no invented SWE or new shader. Ordinary opaque PBR can use an explicitly approximate untextured factor proxy, unsupported graph/transparent/slab/team materials remain unchanged. Dry restores the authored material, and uniform flat quads remain indexed. Native frame/auto driver accepts an optional authored material provider. Grass samples the same frozen snow offset, keeps roots at original substrate, omits conservatively fully buried blades/heads at existing LODs, preserves fire/wind and authoritative coverage, dirties only intersecting patches. Partial burial relies on terrain occlusion; no plant mortality/canopy snow or new fine tessellation. Existing PHYSIS SWE and planetary water/bulk owners unchanged.

Exact standalone C++20 policies compiled and run on Linux Clang and GCC (portable Fixed on GCC), warnings-as-errors and UBSan: both PASS, identical 100000 area allocations, 1649666 bins, 91785 clipped requests, 2848500 triangle buckets per variant; load unit and burial checks. 20 source/identity checks PASS. Authored optional real `physis_snow_box3d` fixture and extended `terraweave_review_fixes` material/burial regressions; native CTest, full build, actual renderer/Box3D, Metal/Vulkan, Studio, catalog, visual/performance NOT RUN. Fine planar tessellation, planet fine seam tracks/material rendering, sleeping/load policy and automatic native app wiring remain. See `docs/agent-handoffs/physis-snowpack-stage20i5a-2026-12-02.md` / `docs/handoffs/macro-stage20i5a-snow-native-2026-12-02.md`.

### Stage 20I5B1 — physically triggered nested snow terrain

Opt-in `SnowTerrainBinding(SnowRefinementConfig)` derives a complete immutable `SnowRefinementPlan` from the committed, centimetre-quantized sparse snow-track depressions and their conservative interpolation support. No camera, distance, visual LOD, or current pin set participates in the physical resolution decision. Default factor=1 retains the previous uniform geometry. Explicit factor=2..8 uses nested resolution (base-1)*factor+1 <=129, maxMarkedTiles <=4096, and a caller-reserved stable disjoint collider-ID block per tile at least 2*(fine-1)^2 and <=65534. Example: 16m tile, base 33, factor 4 -> fine 129 and reserve >=32768 IDs per tile. Reject incompatible base/factor or coverage budget overflow rather than silently choose view-dependent precision.

Fine tiles whose track support touches a common edge request identical fine segments on both sides; a fine/coarse edge retains precisely the coarse vertices/segments. `visitSnowNestedTriangles` collapses unused fine boundary vertices to canonical coarse indices and omits zero-area triangles, preserving +Y winding and complete projected coverage. Compose physical heights from existing Earthworks and snow offset, emit one actual triangle list for model, SpatialWorld, existing Box3D publisher and LumaWeave GI. MACRO material buckets use the same stitched vertex indices, not a second tessellator. Existing uniform/non-snow/cave paths remain unchanged; no implicit cave composition. Coarse vs refined geometry remains an approximation of the continuous depth field. Fine geometry is whole marked tiles, not per-blade or arbitrary sub-tile tessellation; actual resolution is capped by configured base/factor and may still undersample very narrow marks. Existing NavMesh samples the continuous frozen height offset; it is not exact triangle contacts.

Runtime preflights all physical pin reservations, retained leases, unused reserved ID space and old/new triangle high-water (<=4M) before publishing any tile in this call. Reservation and nested grid policy remain immutable for coordinator lifetime; host must hold reader exclusion across partial publication, allocate unique stable blocks for gameplay pins and keep original terrain owner disabled. Changes to track halo or edge mask queue affected resident replacements; no track means base resolution; restore-force rehydrates. Native frame driver uses the existing binding argument. Per-tile copy/commit and RHI idle gates remain correctness-first; no measured performance claim or automatic app enablement. No new authoritative snow mass/state.

Exact standalone C++20 topology kernel and oracle compiled with Linux Clang and GCC -O2 -Wall -Wextra -Werror -pedantic -fsanitize=undefined -fno-sanitize-recover=all; both PASS: 736 stitched meshes, 3709504 triangles, 2000 randomized plans each, exact boundary segment multiplicity, +Y projected winding, projected area and symmetric seam flags. 17 source/identity checks PASS. Native review fixture authored for real PHYSIS pressure contacts, 3D fine/fine and fine/coarse edges, reserved range refusal, matching mesh/GI triangle counts and rollback. Full native/CTest, Box3D, Metal/Vulkan, Studio, catalog, actual visual/performance NOT RUN. Planet fine seam tracks/material rendering, tree/canopy cover, sleeping support and meltwater owner routing remain. See docs/agent-handoffs/physis-snowpack-stage20i5b1-2026-12-02.md.


### Stage 20I5B2a — seam-continuous planetary contact relief
Opt-in `engine/world/TerraWeavePlanetSnowTrackField.h` freezes the same-tick committed planetary snow/contact ECS into immutable sparse per-body depressions and area-weighted mean corrections in Q16 metres. `PlanetTrackChart` uses the actual `game::kSphereFaces` basis, integer half-grid nodes averaging incident physical bins (two at an edge midpoint, three at a cube vertex, four at an ordinary bin corner), and bilinear interpolation; exact shared chart coordinates match across rotated/reversed face seams. No dense fine sphere, invented diagonal through a cube corner, new persisted state, or camera/genre-dependent physics. Missing bins are zero. `PlanetSnowTrackField::snowDepth` applies a bounded residual to owner-supplied coarse depth; positive correction is limited by existing depth, so dry surfaces remain dry. Derived geometric smoothing is not exact fine-volume reconstruction. `PlanetTrackChart::plan` marks all parent cells touched by depression or mean support including face seams, returns reciprocal fine-edge masks, and rejects invalid input or more than 4096 marked cells across the entire field. Existing tapered PHYSIS query is unchanged for compatibility. Live fine mesh, collision, GI and MACRO material publication remain pending in 20I5B2b; this source does not install a runtime owner. Standalone exact C++20 kernel and test blobs: Linux Clang/GCC UBSan both PASS, each 144961 seam alias comparisons, 41760 boundary nodes, 4814 exact representable bin centres and 20 plans. Native PHYSIS contact regression and CTest target authored, full native/engine/GPU/Studio/catalog/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2a-2026-12-02.md`.


### Stage 20I5B2b1 — shared physical planetary snow triangles and Box3D source
Opt-in `freezePlanetSnowFineSurface(world,substrate,PlanetSnowFineConfig,previous)` captures the existing committed coarse snow and contact field at the same tick. Default physical factor 16; explicit powers of two 2..128, maximum 4096 marked cells and 4M fine triangles across bodies. No camera dependence. The shared nested chart kernel keeps the old planar ratio limit of 8. Fine vertices interpolate the actual existing coarse chord triangles with the original diagonal, apply the bounded radial contact residual and retain Q16 physical depth and cell UV; unrefined edges collapse to coarse vertices. Exact rational CubeSphere alias selection and all shared sampled boundary positions/depths checked before returning a snapshot; corners shared with unmarked cells must stay coarse. Reject inverted/degenerate geometry and out-of-range vertices. Immutable per-cell meshes are reused when identical. The existing coarse 1/16m snow corner quantization remains the baseline, so very shallow or undersampled tracks may not affect geometry; this is not exact fine mass reconstruction or a curved replacement terrain authority.
`PlanetTerrainCollision::publish` optionally consumes the snapshot's `PlanetSnowFineMeshSet`. Replace (not overlay) existing cell triangles within the same tile owner, weld exact body-local positions, keep untouched tile handles and reject over 65536 vertices/131072 triangles per tile or float-degenerate triangles before native writes. Existing per-body transactional creation and old handle retirement preserved; no overlapping second physics scene. `PlanetSnowTerrainPublication::publish` requires explicit fine-consumer opt-in, tracks fine identity with the monotonic epoch, requires affected and previously affected body pins, and passes the same immutable snapshot to the render callback. **GameView currently rejects/quarantines fine snapshots**: actual renderer/GI/MACRO material binding must consume this geometry in 20I5B2b2 before a game enables fine publication. No claim of live rendering or complete cross-system acceptance.
Exact standalone Linux Clang and GCC C++20 with warnings-as-errors and UBSan: both mesh oracles PASS, each 672 stitched meshes, 4146624 triangles, 3132 shared synthetic cube edge segments. Both original planar topology oracles rerun PASS after refactor, each 736 meshes, 3709504 triangles, 2000 randomized plans. Authored optional real Box3D contact-seam/raycast/rollback fixture; full native/engine/CMake, actual CubeSphere+ECS adapter, GameView, GPU, Studio, catalog, visual/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2b1-2026-12-02.md`.


### Stage 20I5B2b2a — exact planetary snow leaf render publication
`PlanetSnowRegionMesh.h` / `buildPlanetSnowSurfaceRegion` project the immutable fine set and existing coarse Surface into bounded chart regions (up to 16x16 cells). Fine cells replace coarse triangles, exact Q16 positions/depth are welded by chart coordinate; mismatched samples, invalid triangles and region caps (65536 vertices, 131072 triangles) reject. Complete six-face coverage is checked, including rejection of missing odd-size quadtree strips. `PlanetRenderer::bindFineSnowMesh(fine,substrate,exclusive)` stages all physical leaves of each affected body, compares actual boundary segments and depth/position across canonical CubeSphere aliases, converts the exact body-local positions to float as Box3D does, preserves the existing terrain color/splat/fog attributes, computes area-weighted normals from the actual triangles, and uploads indices without skirts or geomorph. Explicit aggregate 4096 leaves, 4M total triangles, 256 MiB candidate GPU buffers and 262144 unmatched boundary-segment cap; old+candidate fine buffers may coexist until commit. On any failure discard staged allocations, keep old leases; on success replace after exclusive resource-idle proof. No reuse across changed complete fine identity yet. Same immutable identity/substrate avoids reuploads; physical edits mark stale, shutdown/world reset retire buffers, cave selection/capture/cut and authored/synthesized detail composition refused. Affected body draw uses only its physical leaf buffers with conservative frustum bounds and no parent/far-sphere/horizon fallback, ocean projection consumes the same buffers. Ordinary bodies retain old CDLOD. `GameView::bindPlanetSnowSurface` now accepts the fine snapshot through the existing barrier, validates geometry/substrate identity, invalidates pending frame leases, and quarantines failure/stale bindings; clearing fine restores ordinary render. Host still must opt in to fine collision publication with exclusive readers. Whole-body leaf rendering is correctness-first and can be costly or refused on large/odd topologies. Existing material shading is unchanged; normals may differ between leaves, and camera/picking/vegetation queries still use coarse PlanetSurface. Actual MACRO optical shader/material buckets and LumaWeave geometry publication remain pending 20I5B2b2b. No actual native draw/visual or end-to-end physics/render proof yet.
Exact standalone region helper/test built and run on Linux Clang and GCC C++20 with -O2 warnings-as-errors and UBSan: both PASS, each 600 mixed regions, 1692484 exact source triangle comparisons and 851642 welded vertices, coverage holes/duplicates and malformed/budget refusal. Previous nested grid and cell mesh dependency hashes matched. Authored `planet_snow_leaf_publication` recording-RHI native fixture for actual upload bytes, identity reuse, failed allocation rollback, stale geometry/idle refusal and clearing. Native fixture and full engine compile, CMake/CTest, real GameView/Box3D/Metal/Vulkan, Studio, catalog, visual/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2b2a-2026-12-02.md`.


### Stage 20I5B2b2b1 — physical planetary snow GI and optical proxy
`engine/world/PlanetSnowGiPublication.h` replaces explicit existing host-owned terrain GI chunk IDs through the existing GiGeometryScene and CPU/GPU target publication API. The host supplies complete six-face region covers, ownership/no-overlap proof, frozen body-local -> GI projection, actual linear substrate albedo per triangle, and reader/target/frame proof. Uses the identical fixed physical region triangles (fine replaces coarse), caps aggregate work (default 1M triangles, max 4M, 4096 regions), rejects malformed geometry/IDs, conflicting epoch and foreign chunk identity, and stages the existing scene before target acknowledgement. Unrelated chunks retain identities; target refusal leaves the live GI scene unchanged. Frame revision changes require explicit host reprojection of unrelated sources and full probe invalidation. Dry/current snapshots rebuild existing slots rather than restoring stale baseline. Scope is fixed for adapter lifetime; host owns initial baseline and retirement. `PlanetSnowTerrainPublication::publish` adds optional GI callback receiving the same snapshot and epoch after collision/renderer. Once opted in it cannot be omitted, including melt; readers must remain excluded until global readiness (no multi-owner rollback).
`MacroSnowOpticalWeight.h` shares the existing bounded far-opacity approximation from MACRO coating depth. Fine planet vertices carry quantized opacity in the existing color alpha byte; existing GLSL/MSL planet shading blends a linear snow tint after authored triplanar shading, only on exact fine bodies and never on ocean/ordinary terrain. No vertex/uniform size change. GI uses the mean of the three exact alpha bytes for diffuse color with the same tint and supplied substrate albedo. Planar PBR fallback reuses the helper. This is an optical proxy, NOT real MACRO grain replay or BRDF; coarse-only planetary appearance remains legacy. Exact picking/ground queries still pending. Native host must explicitly bind GI; no automatic application wiring or live probe proof. Existing `CavePlanetGiViewFrame::capture(...).projector()` can supply the actual LENS/body transform without another projection implementation.
Actual isolated Linux Clang/GCC C++20 UBSan both PASS: each 200001 depth samples and all 16777216 alpha triplets, monotonicity, quantization bound, mean/permutation, invalid input and dry preservation. Exact Git blobs verified. Authored native GI scene/BVH target-refusal/rebase/melt/lease fixture, recording-RHI alpha check and optional Box3D multi-owner GI acknowledgement regression, **NOT RUN**. Full engine, native CTest, actual GI/Metal/Vulkan shaders, Studio, catalog, visual/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2b2b1-2026-12-02.md`.

## Authoring a transition between two materials

Place `aiverseMacroParticleMix` in the primary glTF material's `extras`, alongside its existing `aiverseMacro` profile. The `material` index refers to a distinct secondary entry in the same asset's `materials` array. Use two opaque PBR materials and an unmixed secondary material. Either material can carry its own MACRO profile. A primary material with a MACRO profile uses its metric UV repeat. For an ordinary primary material, one UV unit represents one metre. Use the same `TEXCOORD_0` chart and phase at a shared boundary so a particle remains attached to the surface during camera motion.

```json
{
  "version": 1,
  "material": 1,
  "fraction": 1.0,
  "weightSource": "COLOR_0.a",
  "cellMetres": 0.00055,
  "seed": 31
}
```

With `weightSource` set to `COLOR_0.a`, paint vertex alpha on the transition surface. Set `fraction` to 1 to use the full painted range. A zero weight selects the primary material, a unit weight selects the secondary, and an intermediate weight controls the share occupied by secondary particles. Use `weightSource` set to `constant` and set `fraction` directly for a uniformly mixed patch. `cellMetres` sets the physical scale of the selection pattern. Reuse the seed and chart across adjacent primitives that share the same mix.
## TerraWeave integration: selected clipmap occluders (6c1)

On integration/terraweave-macro-20261130, the selected opaque ledger
supports explicitly replayable custom CPU indexed draws with a disjoint
custom owner namespace. Renderer3D dispatches bind-only callbacks from
the sealed current view. Unknown custom draws still block composition.
GeometryClipmapMacroReplayCapture records the actual regular/masked/seam
ranges and original U0/U1 plus exact PBR/VT/material resource leases.
Native/base passes output ordinary owner/depth; candidate retains
occluding depth with missing candidate state. No terrain analytic
eligibility or candidate hit is fabricated, no native depth change,
no second mesh or visibility selection. The tile callback must be armed
before terrain registration; unsupported state keeps ordinary rendering.
Native terrain relief/point variants and hardware raster acceptance
remain pending. See docs/terrain/geometry-clipmap.md and stage 6c1 handoff.

### TerraWeave integration stage 6c2a — native grain source contract

Use TerrainControlMacroGrains.h and GeometryClipmapMacroGrainShaders.h
on the isolated integration branch. The new 32-slot U6 ABI reuses
AnalyticGpuParams and the U5 fixed metric chart. Main, native-centre
and candidate share the canonical grain trace; base has no depth
displacement. Eligibility is per fragment from the actual near terrain
control and a certified single flat, non-detiled neutral chart. Only
complete grain hits produce candidate state 1. No duplicated geometry,
solver or color refinement. Baked substrate, mixed materials and
displaced base deliberately remain ordinary until composite/continuous
relief is supported. These permutations are NOT connected to the
production renderer yet. Existing ordinary occluder replay is unchanged.
See the 6c2a handoff for verification and remaining native gates.

### TerraWeave integration stage 6c2b — exact native grain routing

The optional HDR clipmap replay adapter now prewarms the four canonical
grain phase pipelines and holds a frame-local U6 publication. Main and
scratch bind the same view/material/fence/projection and actual selected
direct/VT and regular/seam routes. Capture actual main grain mode and
refuse mismatched replay rather than manufacture eligibility. Existing
Renderer3D selected-command ledger, shared tile demand planner and
composition guards remain authoritative. Demand is one conservative
near-control region after actual grain draws, not visible sample proof.
Unarmed or refused routes remain ordinary; incompatible known receiver/
MRT/debug paths are excluded. No default scratch owner, new mesh or
point cloud. Grain-only flat single near charts with U5 are supported
in source; mixed/continuous/composite substrate relief remains pending.
Native compilation and hardware validation NOT RUN.

### TerraWeave stage 6c3a — shared continuous-height ray and array publication

Reuse the canonical NormalHeightTile, signed RG16 encoder, packHeightReliefGpu
and continuous bilinear cell/root traversal. The external terrain asset
owner publishes a bounded padded array (max 4 MiB), exact logical
dimensions retained; no new material database/solver/mesh. Slot 14,
15 texture slots, original PBR phase UV/gradients; U6 keys.w is
one-based layer for relief, zero for grain-only. Main/native/candidate
trace the same canonical field, base keeps original depth; preserve
authored normal-map shading on height hits. Original PBR/appearance
is evaluated at the actual hit. Optional HDR routing keeps exact
texture/material/U6/projection/fence and actual main pipeline; no
analytic upgrade during scratch replay. Pure continuous demand 2x2,
grain-capable up to 4x4. Geometric chart availability no longer requires
nonzero procedural colour. Single near non-detiled neutral-scale charts
and supported metric slopes only; baked granular slot uses substrate
alone. Mixed/detiled fields require a complete combined-field solver,
not averaged separate depths. Importer/host scratch registration and
real native GPU acceptance remain open. See stage 6c3a handoff.

### TerraWeave stage 6c3b — certified combined height ray

Combined detile and height-contrast fields are not bilinear charts.
Reuse canonical signed RG16 relief, terrainVirtualTap and
terrainControlHeightBlend; actual combined height is evaluated along
the ray, never average two independently intersected depths. Retain
asset-time periodic derivative bounds in existing U6 relief grain.yz;
shape.w certifies normalized height extent. Both mixed slots require
published relief. Height contrast requires certified normalized direct
sampling; VT contrast remains excluded. Paint-only VT blend, detiling,
rotation and scale are supported when the near/metric/boundary guards
and monotonicity certificate hold. Bracket unique positive root and
refine in 18 iterations, retain farther endpoint; preserve ordinary
surface if nonmonotone/incomplete. Same field and gradients for
main/native/candidate; base remains original. No new resource or mesh.
MacroCombinedReliefRay.h is the reusable standalone CPU oracle.
Nonmonotone and VT height continuity, composite and residual relief,
native pass parity and real GPU acceptance remain open. See 6c3b handoff.

### TerraWeave stage 6c4b — selected-triangle displaced residual

MACRO 16B2 pinned at a09fd260 merged into the joint branch. Terrain
adapter now certifies identical explicit signed height/actual
displacement level-zero source and amplitude at asset publication,
retains optional finest original height slice in the existing atlas,
and traces only fade*(strength*H-D) relative to actual displaced
triangle. Reuse shared canonical array anchor and combined root oracle.
No full-height addition, extra mesh or new texture binding. Distinct
residual U6 tag and exact reference/lease/pipeline provenance across
main/native/base/candidate. Single effective explicit-height chart,
finest regular fully pinned same-word cell, no detile, rotation/scale
and moderate slopes subject to strict monotonicity and clearance
guards. Negative/incomplete stays ordinary. No default host proof
publication or arbitrary mixed/grain/normal-derived residual claim.
Native Metal/Vulkan/receiver parity NOT RUN. See 6c4b handoff.

### TerraWeave stage 6c5a — split grain chart and grain-local colour

Terrain-only U6 appends 32 exact per-slot origin-cell/phase records
(4096 bytes total, unchanged 3584-byte prefix). Portable integer
division of centimetre delta by represented binary32 cell size,
floor modulo 2^32 and local fraction. Final terrain detail source
uses local cell lattice for canonical intersection, unsigned global
cell identity for the same hash, including height-anchored grains.
Do not use the global float chart offset for grain identity.
Preserve existing shader bounds, source geometry and replay lease.
Main/Candidate pigment reuses the canonical grain-local kernel,
existing chart-colour and raw PBR albedo, U5 appearance parameters
and the actual grain hit/seed. No double chart refinement; no
general model ABI change. Local raster/depth precision and coarse
appearance chart still limit extremely close views. Real native
and visual acceptance pending. See stage 6c5a handoff.

## Stage 6c5b — bounded nonmonotone and exact mixed residual

Retain the strict monotone path. MacroBoundedReliefSearch and its shared
GLSL/MSL helper traverse a complete certified positive-ray envelope
right-first, with endpoint Lipschitz exclusion, 24 pending intervals
and 128 visits. Require a positive witness and bounded rightmost root
envelope; clipped, invalid or incomplete results keep ordinary depth.
A negative initial residual is not a miss for a nonmonotone field.

For the displaced residual, require both participating explicit-height
slots to certify the actual level-zero red bytes and physical amplitude.
Reconstruct UNORM8 from normalized RG16 before periodic bilinear
filtering; certificate requires at most one RG16 code error per texel
so existing two-code slope headroom covers recovered edges. Reuse
canonical four detile taps, rotation/scale and height-contrast blend.
Subtract the actual interpolated displacement and affine gradient,
never add full displacement again. Preserve exact original slice,
proof/lease, finest regular pinned same-word triangle, control clearance,
native/replay and base depth rules. No new resource or ABI.
Direct combined height contrast retains its existing source certificate;
VT combined height contrast, arbitrary slopes, residual composite grains,
automatic importer/proof publication and full GPU acceptance pending.
Isolated exact C++20 headers: 100000 analytic-oracle cases PASS
(88549 hit, 9208 miss, 2243 safe incomplete). Canonical source adapter
checks and 3840 binary32 red-recovery cases PASS. Repository native
CTest, shaders, hardware, visual/performance and catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c5b.md`.

## Stage 6c6a — imported terrain MACRO asset publication

Use TerrainControlMacroAssetImport.h at the asset/worker barrier:
buildTerrainMacroImport consumes the exact immutable original PBR
publication, terrain palette and decoded source records tied to that
generation and its resolved layers. Preserve authored metric; require
actual explicit height source match, canonical linear normal pixels,
complete certified red mip chain for displacement. Canonical normal/
height bake and padded relief budget; per-slot refusal retains other
materials and ordinary PBR. Never infer displacement strength.

At render-owner asset commit, publishTerrainMacroAssets validates
live array dimensions/layers/mips/format and exact plan/source evidence.
TerrainMacroReliefPool owns only optional signed relief arrays under
the shared Device ledger; reuse exact immutable palette, evict only
completed/unretained slots, quarantine failed partial transfers.
Compose original asset markUsed with exact relief fence, retain original
base/VT owners. Rebind displacement to the enriched publication and
certify residual source once at commit. Keep asset lease; never rebake,
upload signed array or scan proof per frame. Explicit pool shutdown
after all view/material leases and GPU work are released.

prepareGeometryClipmapImportedView consumes the asset publication and
existing atlas/phase owners, prepares optional displacement/canonical
geometry and reuses an exact unchanged previous view. Optional failure
keeps ordinary geometry when healthy. drawTerraWeaveImportedClipmapDiagnostic
delegates to the existing sparse masked ownership barrier, not default
production activation. Actual host decoded-source loader and production
switch, VT continuity and receiver/pass parity remain pending.
Exact isolated C++20 pool/validator bodies with test doubles:
46080 mip, 18432 normal and 1000 lifecycle scenarios PASS. 13 source
contract checks PASS. Repository/native GPU and catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c6a.md`.

## Stage 6c6b — stable MACRO height source with VT color/normal

VT gutters alone do not certify a continuous streamed height field:
different resident mips/parent fallback may disagree across pages.
TerrainControlPbrAssets::macroStableDirectHeightMask is an immutable
per-slot policy (default zero for legacy materials). Apply only with
the actual owner's linear/repeat certificate and normalized live
R8/RGBA8 direct array extent <=16384. Reuse shared
terrainControlMacroBlendExtent for the existing U6 slope contract.
Imported MACRO plans default stableHeightBlend=true, can opt out;
choose planned relief slots independent of optional allocation success
or view detail cap. Original asset mappings are not mutated.
Use existing U3 height layer -1; keep color/normal VT bindings, U3
640 bytes and U6 4096 bytes. No extra texture, resource or owner.
Combined nonzero height contrast reads both ACTUAL direct height
sentinels from the bound U3 (direct shader uses true); require both
slope certificates. Naturally direct VT height also works. Retain
same tex5 explicit gradients at the final hit. Actual virtual height
fields remain refused for contrast rays until continuity is proven.
Guarantee concerns residency independence at fixed UV/gradients,
not invariant mip choice across cameras or raster sampling rates.
Feedback session identity includes exact logical routes and stable
mask; retire stale session before changing routes. Skip inactive
channels in canonical 48-entry cycle without dropping active
overlay/tap/mip selections or advancing on refused capture.
Exact isolated C++20 routing/metadata and scheduler tests PASS:
10000 masks, 11560000 slot pairs, 60000 identities, 46092 metadata,
1152 schedule cases and 336 cycles. All 32 final relief source
variants PASS. Full native/visual/performance/catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c6b.md`.

### Stage 20C — user-authored MACRO Surface Graph

The existing Texture Graph typed DAG, editor, save/parameter/function/reuse, MCP catalog, validation and bake pipeline remain the only authoring owner. New bounded scalar nodes: macroGrains, macroFibres, macroCells, macroVeins, macroCracks, macroPores, macroFlakes, macroScratches. Each declares tileMetresU/V, featureMetresU/V (integral 1..256 repeats), relative width, jitter, density, uint32 seed, and chart axis u/v. Deterministic wrapped sites, at most nine candidate sites (three for directional rows), and resolution-based feature fade. These are artistic periodic morphology masks, not measured botanical models, exact cell SDFs or persistent primitives. Pores/cracks become recessed with negative amplitude. macroHeight maps a mask into signed physical metres encoded about R=.5; macroLayer adds signed layers and clamps to the shared bound. The existing normal node gains an explicit normalMetric=physical mode using tileMetresU/V and reliefBoundMetres for tangent gradients; legacy mode stays unchanged. Native CPU interpreter and existing Metal/Vulkan fused/materialized shader source paths consume the same validated definitions. All dimensions remain subject to the existing graph pixel-node limits.

Eight editable starter graphs: macro_leaf, macro_grass, macro_bark, macro_wood, macro_sand, macro_stone, macro_brushed_metal, macro_fabric. Existing texture graph catalog and templates expose these without a second editor. Compose arbitrary supported graph operations and functions, customScalar or formula nodes; no arbitrary native code injection or analytic Custom SDF intersection in this stage. Native surfaceGraphMetric/Profile checks that the physical normal reads exactly the exported height node, all ancestral morphology nodes share the metric chart and all signed layer nodes share the bound; maximum 512x512. The existing texture_graph_material_variant operation now accepts macroSurface=true and binds height.png, generated normalMap and a validated normalHeight MACRO profile through the normal material_set transaction. Studio's existing baked-set variant controls expose a Create MACRO surface material action. Texture importer metadata remains the existing owner; verify linear height/normal before use. The physical normal derivative uses the same quantized linear UNORM8 red samples as the exported height, including CPU, fused, two-pass and materialized shader sources. Red UNORM8 has no exactly zero signed midpoint (R=128 decodes to bound/255); this preserves the existing authored-height encoding rather than inventing a new format. Native parity is not verified.

Native glTF extras aiverseMacro.surfaceGraph can embed a valid self-contained graph instead of both authored normal/height images, with mode normalHeight and explicit matching tileMetres/maxDisplacementMetres. prepareMacroSurfaceGraph compiles and evaluates at asset preparation, retains only generated ordinary Model images and material bindings, at most 16 chart pairs/1 Mi texels per Model. No external graph image resolver or per-frame evaluation. Bad graphs, mismatched metrics, budget exhaustion or competing image bindings preserve the ordinary material. Only height and normal are consumed by this native embedded path; other graph outputs can be baked via the existing library route. Alpha Mask leaf/grass material retains existing optical/alpha/geometry owner and can use the generated normal map; analytical depth remains restricted by existing renderer admission (opaque eligible sources). This is a baked continuous relief authoring path, not arbitrary graph ray tracing, micrometre resolution beyond texture sampling, true fibre/vein solids, transparency-depth parity, or a new BRDF. The existing analytical grain/fibre route remains independent. No native build, CTest, GPU shader compilation, physical GPU, Studio typecheck/build, MCP runtime, catalog or visual acceptance executed. Authored CPU and source regressions for periodicity, distinct morphology, signed heights, metric consistency, template compilation, native Model import, and all three existing GPU source paths.

Example use: load macro_leaf in Texture Graph, modify physical scales and nodes, save the graph, Bake set, then Create MACRO surface material from an existing foliage base. Existing material library stores the new material and baked texture references; subsequent user edits require a new explicit bake/variant. No automatic overwrite or mutation of the base.

### Stage 20D — direct analytical Surface Graph ray program

The existing Texture Graph validator/parameter/function expansion remains the authoring owner. SurfaceRayProgram::compile lowers only the reachable pure scalar height closure, with one validated physical normal output and common metric tile/bound. The admitted operations are the eight macro morphology masks, constant, signed macroHeight/macroLayer, add/subtract/multiply/min/max/invert/remap/blend. At most 24 instructions and six morphology nodes. No arbitrary shader text, texture input/readback, discontinuous threshold or user SDF callback is admitted. Unsupported graphs remain on the existing baked path. A program is independent of the graph's authored bake resolution. The common morphology kernel now takes an explicit fade; texture baking preserves the previous resolution policy, while direct evaluation uses the physical projected footprint and a UV precision floor.

The CPU reference and generated MSL/GLSL functions evaluate the same scalar field continuously at any canonical chart UV. Each node also propagates a conservative local range bound: use the square-root edge modulus for ellipsoidal grains rather than an invalid global Lipschitz constant, bounded distance/row gradients for the other shapes, and clamped scalar arithmetic for composition. The ray query searches the positive displacement interval from farthest local displacement toward the source plane (nearest to the observer), with a 24-entry stack and 128 interval checks. It discards only intervals excluded by the propagated range plus numeric margin. An admitted root has a finite bracket width <= max(1e-12 m, 0.0005*authored bound); near-contact is reported separately from a bracketed root. An ambiguous interval or work/coordinate limit returns Indeterminate and no usable displacement, never a partial farther winner. Negative relief retains base coverage, rear/grazing rays retain the base. Finite-difference chart normals accompany successful contacts. This is a bounded positive height-field ray solver, not a proof of arbitrary SDF intersections, exact silhouette changes, exact floating-point interval arithmetic or micrometre world-depth precision.

MacroSurfaceRayGpu.h emits graph-specific functions from validated numeric parameters/opcodes, using the existing Metal/Vulkan Texture Graph source conventions. compileSurfaceRayCompute adds a diagnostic 1..256-query compute entry, two aligned 32-byte ray/result records (two vec4/float4 each), existing two storage bindings, no height texture/mesh/new persistent GPU owner. The CPU query and GPU functions have explicit Invalid/Miss/Hit/Indeterminate/NearContact statuses. The actual shared Metal/Vulkan texture-graph RHI acceptance fixture now authors a real dispatch/readback of seven procedural queries against CPU results; no execution is claimed. CPU regressions cover vertical grain hits, signed recess, footprint fade, periodic wrapping, resolution independence, unsupported operation refusal, each morphology range envelope, all eight starter graphs and shader source/ABI guards.

The new functions are NOT yet attached to ordinary Renderer3D/STRATA/MACRO replay, LumaWeave BVH, alpha-masked/transmitting receivers or Studio live ray preview. Existing baked material behavior remains the runtime fallback. Graph source-specialized shader caching, actual material/selected draw identity, depth and normal integration, and bounded per-view ray work must be implemented before activating this route. No new asset format, simulation state, persistent object, raw user code execution, or claimed arbitrary SDF support. Build, CTest, shader compilation, physical GPU, Studio and skill catalog NOT RUN.

### Stage 20E — immutable surface source and standalone raster specialization

Embedded MACRO surface graphs retain a runtime-only immutable SurfaceRayBinding on the existing Material when the same validated Texture Graph lowers to SurfaceRayProgram. Paired baked charts remain mandatory ordinary Model images. Supported graphs transfer decoded bytes into the existing sharedRgba generation owner before upload; unsupported graphs remain baked-only. The binding holds weak height/normal generation identities (not bytes), physical metric, chart extent, and exact specialization key. Copying a material preserves the immutable binding; replacing a chart, changing the physical profile or normal scale, explicitly assigning an imported normal, incompatible optical state, borrowed/cache/portable alias or failed native format validation refuses the analytic candidate. Alpha Mask and transmission retain baked shading. No new graph asset format or GPU ownership.

SurfaceRayProgram::specializationKey encodes explicit opcodes, scalar/morphology fields and physical metric rather than hashing JSON or object padding. Equivalent closures with different bake resolutions reuse the same source; changed parameters cannot collide by hash. SurfaceRaySourceCache is a bounded owner-thread cache of generated MSL/GLSL FUNCTIONS (16 variants and 512 KiB total source+key bytes, fail closed, no implicit eviction). It is not a native pipeline cache; its owner must separately account for native phase/backend/render state and GPU fences. Renderer3D records a validated optional binding on actual selected CPU mode-3 opaque draw commands and checks retained binding identity on replay; this is candidate provenance only, not a new selected pipeline. The selected draw, geometry, baked mode, temporal receiver route and RHI ABI remain unchanged.

injectSurfaceRayModelShaders authors an atomic source-specialized standalone opaque PBR variant using the existing height-relief depth/UV/gradient/metric-chart machinery. A bracketed direct hit writes the projected depth and the analytical geometric normal without doubling the baked normal slope; a certified miss at a supported angle keeps base coverage. Invalid, NearContact, Indeterminate, out-of-range projection or incompatible metric/angle continue through the existing baked height kernel. No new sampler slot, buffer or mesh; the baked texture remains bound as fallback. This source adapter is NOT selected by production Renderer3D; native pipeline admission, compile/failure fallback, aggregate per-view work cap and matched HDR/D32 raster acceptance are still required. GPU/STRATA/ICB source certification and thin/alpha/Luma receivers are not activated. No native build, CTest, shader compiler, physical GPU, Studio or catalog run.


### Stage 20F — renderer-owned direct Surface Graph PSO and view admission

Opt-in native route: `AIVERSE_MACRO_SURFACE_RAY=1` or `Renderer3D::setMacroSurfaceRay(true, rasterSites)` after beginScene. First ordinary HDR opaque pass on Metal/Vulkan only, with exact current colour/depth extent, rigid single-instance full source CPU range and existing mode-3 admission. The original screen-selected baked/base PSO and validated chart remain available before attempting the source-specialized PSO. Physical feature/projected-scale check and fragment footprint filter limit the direct route; the direct-only mask can admit mode 3 when the procedural feature is potentially visible even if the original baked chart mask omitted it. On failure the original screen-selected mode and resources are unchanged. Checked native binding is mandatory for the single-sample PSO; reported multisampled resources are excluded. Alpha/mask/transmission, instancing/MDI, GPU-selected LOD/STRATA/ICB, alternate/coarse ranges, G-buffer/capture/temporal/Luma receiver paths retain the previous route. No new mesh, texture slot, uniform ABI, depth attachment, graph or ECS owner. This is a conservative experimental route, default off; not general MACRO3/volumetric SDF or universal receiver parity.

Renderer-owned source cache uses canonical immutable entries as the additional ModelShaderKey field. Existing shader/PSO caches and fenced retirement own native handles; at most 32 graph-specific native pipeline variants (including failed variants) per program generation, existing 16/512 KiB source cap. No async warmup/automatic native compilation for incompatible permutations. On source cache, shader/pipeline creation or checked binding failure use the already valid baked route, retaining diagnostics as counters. A failed checked draw is reported and blocks composition; no guessed duplicate draw or completion claim.

Before attempting a direct PSO or a direct local replay, charge viewport/raster width*height times original selected triangle count, no refund on failed attempt. 8 Mi default, 32 Mi hard cap raster sites and 64 draw attempts per view; each ray separately has the Stage 20D bounded interval work. This is a conservative accounting estimate of candidate raster sites, not a measured GPU time, GPU invocation count, MSAA support proof or a GPU timer. Native graph source draw is checked; only actual encoded direct commands carry the material binding plus exact canonical source receipt. Local native-centre/candidate replay forces that receipt, base remains ordinary. Missing/stale receipt, failed compilation/bind or insufficient replay budget aborts the scratch transaction rather than substituting baked depth for an already direct native draw. Temporal histories remain baked until matched receiver acceptance.

Authored CPU budget/overflow/variant regressions and matched production Renderer3D HDR/D32 acceptance (8x8 baked chart vs direct grains, depth/colour, local receipt and budget fallback) in the shared Metal/Vulkan material fixture. Corrected Stage 20E test shader namespace. No native build, CTest, shader compiler, physical GPU, Studio or catalog run. Default-off status stays until real-device acceptance.


### Stage 20G — graph specialization on selected STRATA frontiers

The existing PortableSource image-alias lifetime proof now also certifies the immutable analytical SurfaceRayBinding. Require the exact live source/device, source revisions, VB, and matching borrowed chart descriptors, then validate the ORIGINAL normal/height image pixel generations and native formats. No arbitrary borrowed handles, guessed material ID, or new geometry. Revocation, stale source revision, chart or normal/profile edit retains the baked route. A portable CPU-selected parent/leaf/merged/compacted primitive uses its actual selected indexed range for work admission and exact selected-command replay. The full graph source identity and canonical chart remain independent of parent/leaf ordinal, camera, bake resolution or index buffer.

For Vulkan GPU-selected STRATA, the existing prepareVulkanIndirectPrimitiveContract sets an optional aggregate index guard only for an authored graph source; it includes both the original fallback and all staged indices. The Vulkan culling kernel reuses the reserved 112-byte push-constant lane and counts emitted indices on the single-instance traversal; a cap violation invalidates the packet and the existing safety compute pass emits the original complete primitive, itself within the cap. No extra pass or CPU readback. The selector records a frame-local CPU receipt for exactly that successful dispatch: device, buffer, metadata, capacity, primitive, token, fallback range and base vertex. Renderer3D obtains the bound from the selector owner, not a caller-provided count or source geometry estimate. Main and tile replay revalidate the existing packet/material/pose contract and charge that aggregate bound, and publish graph source pins only on an actual encoded indirect draw. No guard/receipt, budget, or valid graph PSO means the existing baked path. No guessed indirect command reconstruction, GPU completion claim or change to GPU frontier/temporal history policy for non-graph assets. Legacy GPU-indirect, instancing/MDI, Metal ICB and alpha/temporal/Luma receiver variants remain baked.

Screen admission uses the largest morphology scale plus the far positive constant baseline, rather than the smallest finite-difference step; conservative early selection precedes the shader's continuous footprint fade. Existing STRATA LOD hysteresis remains the selection owner; the same graph/UV/seed specialization is reused across parent and leaf cuts, without screen- or LOD-derived microgeometry IDs. This is not a guarantee of invisible transitions between simplified nonidentical geometric surfaces, changing budget/fallback routes, or arbitrary oblique charts. No new ECS state or material asset format.

Authored CPU checks for physical-scale admission and positive baseline, native portable exact parent/leaf HDR/D32 comparison, actual selected replay, revocation, guarded Vulkan parent/leaf/indirect replay and unguarded baked parity in the existing shared native fixture. Native compilation, shader compiler, CTest, physical GPU, Studio and catalog NOT RUN. Experimental opt-in remains off by default.


### Stage 20H — homogeneous instancing, CPU MDI and Metal GPU ICB

The optional source-specialized graph PSO can now use the existing ordinary instanced model variant, CPU-packed MDI and homogeneous Metal GPU-encoded ICB PBR argument variant. Shared U6/tex13 and existing physical mode 3 remain unchanged; no new material or ICB GPU ABI. Restrict the first batch route to the same Model, exact shared PBR state, immutable resident graph pins with the same specialization key, compatible rigid full selected ranges, opaque single-sided materials and existing native main-view restrictions. The original baked grouping remains valid even when two materials have different graph bindings; such a mixed group is NOT eligible for one graph specialization. No per-command graph, arbitrary material palettes, per-command PBR/VT, GPU LOD alternatives or new visibility sorting.

For CPU MDI use the actual packed or cached ordered command vector, validate contiguous firstInstance coverage and each member's exact index range, and sum indexCount * instanceCount in checked uint64 arithmetic. Conventional instancing charges all members as well. GPU ICB uses the existing homogeneous same-model fixed-range GPU command contract, actual source records and frozen leader graph binding. Charge every potentially emitted member, independent of GPU culling. View-local raster-site limits remain 8 Mi default / 32 Mi hard cap; the 64-attempt cap now also charges the member count of a shared graph batch. No GPU time measurement or claimed throughput improvement; counters distinguish instanced/MDI/ICB submissions, batch members, incompatible batches and indirect fallback.

A checked bind returns a short-lived source receipt with each exact material pin. Publish only after the actual selected command submission; CPU MDI records its actual firstInstance/member ordinal, and GPU ICB must attach the certified original single GPU argument with no LOD alternative before pinning the graph. The native-centre/candidate tile replay uses the same canonical source variant for each member (base remains ordinary) and checks current group/token/argument or CPU range provenance, charging that member rather than an entire instanced draw. No GPU command readback or new geometry selection. If the optional indirect PSO is rejected before encoding, retry the same existing baked MDI/ICB once, then retain the preexisting fallback policy; no duplicate submitted commands. Failed/stale/unbounded replay prevents scratch composition. The prior default-off and temporal/alpha/Luma restrictions remain.

Authored CPU checks for exact MDI coverage, all-member cost, overflow/cap rejection and valid/invalid selected receipts; matched native fixture cases for direct vs instanced/MDI/Metal GPU ICB HDR and D32, exact replay, baked-equivalent missing graph and insufficient budget. Native build, shader compilation, physical GPU, CTest, Studio and catalog NOT RUN. The existing native test fixture invokes the new cases in CPU-only/pooled and separate Metal ICB modes.


### Stage 20I — completed-view GPU pressure and atomic graph tile admission

Optional `AIVERSE_MACRO_SURFACE_RAY_ADAPTIVE=1` or `Renderer3D::setMacroSurfaceRayAdaptive(true)` after beginScene, together with the existing graph opt-in. The ordinary fixed budget remains the default. PRISMA owns up to 16 independent CPU-only governors keyed by stable view ID, forwarded by PrismaScreenLighting. Reuses the existing host-fed completed scoped view GPU timing (sequence, read/completed fence, CPU frame freshness) and MACRO hysteresis; no CPU/FPS estimates, whole-frame substitution, blocking query or new timing owner. A new/cut/retired/changed-size/changed-cap/long-idle view baselines older timing; disabled or incompatible views release policy state. Missing/stale samples do not promote a previously reduced active view. Whole-view pressure is NOT isolated MACRO milliseconds. Medium halves the authored site/member limits, Low quarters them, Balanced/Burst never exceed the caller's cap. No timing at cold start or unsupported provider leaves the fixed cap. Renderer clamps any post-provider limit to the authored hard ceiling before the first main graph draw; all native, MDI/ICB and replay work consumes that same budget.

Before local tile scratch acquisition, sum the actual graph-pinned selected members' CPU index counts or certified GPU bounds once. A tile requires both native-centre and candidate graph work: (native pixels + supersampled sites) times total triangles, and twice the member count. Base is ordinary. A pure checked preflight refuses the WHOLE tile when the remaining budget cannot fit; never begin a known-partial replay, allocate its scratch, consume its draw attempts or publish it to scheduling history. Actual attempted binds still charge independently without refund, including runtime failures. Smaller subsequent tiles can fit. Stats distinguish requested/effective cap, member cap, pressure tier/freshness/sample sequence/whole-view milliseconds and budget-skipped tiles. No new GPU storage, graph/PSO/STRATA/ICB ABI or geometry.

Authored CPU oracle tests for slow/fast hysteresis, per-view independence, duplicate/stale/reset/cap/overflow and exact two-pass replay work; native fixture cases for a cold adaptive view and insufficient remaining graph tile budget preserving the original native HDR/D32 with no replay draws. Native build, shader compilation, physical GPU/CTest/Studio/catalog NOT RUN. The policy is opt-in and does not guarantee a frame-time target, measured throughput, visual continuity across budget fallback, or temporal/alpha/Luma receiver parity.


### Stage 20J — current-only direct graph temporal integration

Optional `AIVERSE_MACRO_SURFACE_RAY_TEMPORAL=1` or `Renderer3D::setMacroSurfaceRayTemporal(true)` after beginScene, together with the existing graph opt-in. The post owner must explicitly implement the canonical graph history veto (`acceptsMacroSurfaceRayTemporal`); PRISMA does, and its screen-lighting wrapper forwards the veto only when not using its legacy history. Ordinary HDR native CPU-selected rigid source draws/instancing/MDI are eligible. GPU STRATA/portable cuts/ICB, temporal + local tiles, native receiver MRT, captures and incompatible receiver paths do not acquire a graph temporal specialization. A potential supported graph temporal view uses ordinary opaque rendering rather than a native MRT that cannot certify the graph source.

The actual successfully encoded graph route contributes a separate current-only member count to the canonical and rigid temporal stamps. A mode-3 baked draw is NOT a graph draw. Canonical unlabelled history and exclusive rigid reprojection are refused if either previous or current frame contains graph members, including graph-to-baked and baked-to-graph changes. This deliberately does not pretend the view-dependent ray solver, footprint filter, angle or fallback produced the same displaced material point in both frames.

For bounded CPU receiver scenes, the existing native-centre metadata pass now reuses the actual selected command's exact graph source and chart provenance. Before allocating any receiver targets or beginning replay, preflight the aggregate graph index/member cost at the full native extent against the same view budget. On rejection publish no receiver metadata; keep the already rendered HDR/D32. Charge each attempted graph bind independently, without refund. The receiver source table marks actual graph members current-only (never eligible for a mapping in either direction), while a stable ordinary neighbouring receiver may still reuse its own previous colour with existing exact D32/owner validation. A graph receipt is not a new depth or motion ABI. No graph history smoothing, per-grain velocity, geometry morphing, persistent GPU frontier identity or cross-view history borrowing. Existing shader-level physical footprint filtering is unchanged; genuinely seamless transitions across simplified nonidentical meshes and budget/fallback boundaries remain to be implemented.

Authored CPU checks for canonical/rigid veto, current-only per-source mapping in both directions, and one-pass receiver budget preflight; native fixtures for graph camera pan, graph/baked transition, insufficient receiver budget preserving native HDR/D32, and independent ordinary neighbour history. Native build, shader compilation, physical GPU, CTest, Studio and catalog NOT RUN. Both experimental graph and temporal options remain off by default.


### Stage 20K — continuous same-chart baked/graph presentation transition

The experimental native graph PSO now has a deterministic continuous transition based on the calibrated physical footprint and front-facing chart angle. The CPU admission still uses a conservative projected upper bound at 0.5 feature pixels; the actual shader blends at 1..3 resolved pixels of the largest contributing morphology and cosine 0.6..0.8. A positive constant far closure ignores the footprint factor, retaining its angle transition. The precision floor includes the possible ray excursion. No camera history, dither seed, geometry/texture/instance/uniform allocation, or new authored material setting.

The shader injector reuses the validated height-kernel chart-frame preamble and preserves the baked implementation. At zero weight evaluate only baked height; at weight one evaluate only the graph hit or certified miss. In the overlap, blend two certified positive-ray endpoints (a miss is the original source position) in position and UV along the same original camera ray, then reproject the blended position for depth. Blend the mapped PBR normal at that UV with the analytical normal, with exact endpoint handling and a finite/degenerate normalization guard. Interpolate the per-hit gradient footprint; never rotate a mapped slope twice. Invalid, near-contact or indeterminate graph results use the ordinary baked path, and a partial transition with an incomplete baked trace does not publish an uncertain blended result. Existing ray and height traversal limits remain; the overlap may evaluate both kernels (the existing fallback already could). Source specialization ABI increments to 2; the exact same specialized source is used by direct/instanced/MDI/ICB and selected STRATA replay.

This is a presentation approximation, not an exact intersection of an interpolated physical height field, not geometry geomorphing between distinct simplified STRATA meshes, and not a guarantee of invisible switching when the solver becomes uncertain, the material changes, or a hard budget/PSO/receiver admission fails. Graph temporal receivers remain current-only. Existing MACRO1 colour and baked-height filters are unchanged. No promise of a measured GPU speedup.

Authored CPU checks for continuous/monotonic footprint and angle weights, exact endpoint distances, positive baseline, and shader specialization/anchor checks. Native fixture compares actual HDR/D32 at matched physical zoom poses, including the zero-weight baked endpoint inside CPU admission and outside admission, and checks original source coverage/positive depth through the overlap. Native build, shader compilation, physical GPU/CTest/Studio/catalog NOT RUN.


### Stage 20L — labelled graph history on the same native ray grid

Separate opt-in `AIVERSE_MACRO_SURFACE_RAY_HISTORY=1` or `Renderer3D::setMacroSurfaceRayHistory(true)`, together with the existing graph/temporal/receiver opt-ins. The canonical unlabelled history and generic rigid reprojection still reject graph members in both directions. The first graph-specific history route uses the bounded CPU native-centre receiver replay already implemented in Stage 20J. It pins the exact immutable SurfaceRayBinding owner (CPU-only program and weak chart generations), actual buffer/range identity, source revisions, current rigid world pose, physical ray direction/eye and projection/grid. No new texture, persistent GPU allocation or model/texture owner. PRISMA retains the existing bounded per-view receiver table and fenced history lifetime.

Graph metadata tag 3 is emitted only in the opt-in full-view replay U7.w lane for a full-weight certified direct graph hit. Miss, incomplete/uncertain/baked fallback and fractional presentation blend retain route 2 and cannot use graph history. Ordinary and local tile replay metadata are unchanged. Compact D32 history keeps the existing exact numeric FP16 11+11+10 depth packing and routes 1/2; route 3 occupies the disjoint exact owner tag range 129..160. Native MRT graph history is not enabled. Current metadata must agree with actual native D32; each previous graph tap must have the same mapped owner and full-hit tag, and native D32 agreement within two ULPs. No loose depth threshold for graph hits.

A graph mapping is allowed only with both history certificates, exact same immutable generation and geometry/material revisions/buffers/range, stable source key and revision, identical proper rigid pose and native dimensions, same ray direction (ortho) or eye (perspective), and unchanged depth/projection coefficients. The identical view maps to the identical texel. An orthographic pan may differ only by integer native-grid XY translation (0.0001 pixel numeric tolerance plus per-pixel D32 validation). Perspective motion, rotation, zoom, depth translation, subpixel pan, camera/object pose change, jitter in either frame, previous resampling, mixed graph/baked routes and camera cut remain current-only. The first graph row uses a negative previous low owner word and integer XY offset in the existing 80-byte mapping row; the shader selects one corresponding native texel rather than bilinear previous-ray guesses. Ordinary neighbours retain the existing receiver mapping and colour clamp. Diagnostics count admitted CPU graph rows, not GPU pixels.

This is a deliberately bounded first real accumulation route, not a previous-view reintersection of arbitrary moving perspective rays or TAA jitter reconstruction. No claim that all graph pixels are stable, that receiver replay equals a direct native graph MRT tag in every driver rounding case, or that performance improves. Existing budgets and source/replay guards still apply. The experiment is OFF by default.

Authored CPU checks for exact generation/pose/projection and integer pan, reject subpixel/zoom/rotation/depth/motion/generation changes, disjoint FP16 tag roundtrip, shader route and strict D32 checks. Native fixture checks actual raw and packed full-hit metadata, warm vs cold canonical HDR accumulation at unchanged native HDR/D32, independent cameras, integer pan, subpixel rejection/reseed and camera cut. Native build, shader compilation, physical GPU/CTest/Studio/catalog NOT RUN.

### Stage 20M — material-local translated graph ray grids

The existing opt-in Stage 20L labelled graph history now admits a rigid receiver translated by whole native orthographic pixels (including combined camera/receiver translation), with unchanged world 3x3 basis, linear view-projection coefficients, world ray direction and exact clip Z/W. Compute the previous-minus-current local clip translation in double from the separate world and view-projection coefficients; do not round a composed matrix and hide a depth change. Perspective remains current-only for independent camera/object movement; exact camera/receiver co-translation may map the identical local eye and all four unchanged local clip rows to the same pixel. No subpixel or jitter accumulation, rotation, scale, depth change, resampling, or arbitrary previous-view intersection.

The immutable generation, actual vertex/index buffers, first index, exact selected index count, base vertex, source revisions, owner and full-hit route remain mandatory. The same 80-byte mapping row and compact route 3 are reused. The GPU still accepts only one corresponding previous native texel with the same labelled owner/route and D32 agreement within two ULPs. No texture, shader ABI, persistent allocation or additional ray traversal. Ordinary receiver mapping is unchanged. Double CPU arithmetic is a conservative certificate, not a guarantee of driver rounding or visual equivalence; failed comparisons stay current-only.

CPU assertions cover integer receiver motion, camera compensation, exact perspective co-translation, subpixel/rotation/depth/extent/range rejection and changed eye/clip rejection. The native orthographic fixture compares warm/cold current HDR/D32, verifies the prior shifted full-hit pixel and strict depth for every changed history colour, and requires nonzero accumulated pixels; subpixel motion must reject. Native perspective co-translation is not tested yet. Full compile, native shader/GPU/CTest, Studio and skill catalog NOT RUN.

### Stage 20N — bounded previous native graph-hit point history

A separate experimental opt-in `AIVERSE_MACRO_SURFACE_RAY_POINT_HISTORY=1` (requires Stage 20L graph history, canonical temporal and receiver opt-ins) permits approximate near-point history for independently moving rigid cameras/objects, including subpixel motion and perspective. It is not continuous previous-view graph reintersection. Exact grid and ordinary rows keep priority. A point row occupies two adjacent slots within the existing 32 x 80-byte uniform array: negative prior high word stores the metric tolerance, the zero-owner second slot stores the inverse mapped projection. No increased UBO, texture, pass, or per-pixel ray trace. At most 16 point sources, fewer when exact/ordinary rows are present.

Require the same immutable graph generation, actual selected index range, minimum graph morphology scale, stable keys/revisions, rigid poses, projection kind, depth convention and native dimensions, checked invertible projections and no jitter/resampling. Reconstruct the current actual hit, project to the previous native grid, select one nearest texel, and require previous labelled full hit and matched owner, D32 within two ULPs of projected depth, and 3D metric separation including both +/-2 ULP uncertainty intervals and a coordinate-magnitude precision reserve of no more than min(50 micrometres, minimum feature/64). The prior inverse transforms that hit into current world coordinates. No bilinear previous graph sampling. Approximate history weight capped at 0.25; exact grid unchanged. This is a conservative near-point heuristic, not exact material identity or a proven error bound for every driver/matrix rounding case. Visibility, discontinuities, poor depth precision or failed matrix checks may discard all pixels. No broad depth threshold. Jitter remains rejected.

`PrismaStats::macroSurfaceRayPointHistoryMappedSources` counts CPU point candidates only, not GPU-accepted pixels. CPU assertions cover priority, saturation, perspective mapping, singular projection and metric/quantization rejection. Native small-subpixel orthographic test authors warm/cold native HDR/D32 equality and real full-hit/metric-checked accumulated colour. Arbitrary perspective acceptance, jitter, thin/masked/transmitting and LumaWeave remain open. No native compile, shader compiler, GPU, CTest, Studio or catalog run.

### Stage 20N1 — native hit projection and prior-depth oracle

Use the direct previous clip projection of the current native depth hit for the optional point-history lookup, not the ordinary reconstructed colour coordinate minus motion. The existing exact integer-grid and ordinary receiver routes remain unchanged. The shader independently vetoes point history under jitter. Retain the strict two-ULP projected prior D32, nearest prior native texel, full-hit/owner and physical uncertainty tests.

`SurfaceRayPointCandidate` / `surfaceRayHistoryPointCandidate` provide a bounded CPU reference of native hit unprojection, previous clip projection, nearest texel selection, viewport/behind-camera/invalid-depth rejection and expected prior D32 in either clip convention. Use this in the physical fixture: for every changed accumulated pixel, inspect the predicted prior texel and its actual labelled hit/depth, not merely the same array index or current-frame D32. The small orthographic pan is 1/128 native pixel. CPU coverage uses a real perspective projection with independent camera translation and verifies that expected prior depth changes. This is still approximate near-point matching; not general perspective/jitter GPU acceptance or a true previous-ray reintersection. Compile, CTest, native shader/GPU/Studio/catalog NOT RUN.

### Stage 20N2 — native point depth precision and moving perspective fixture

The previous point-history coordinate-magnitude reserve could underestimate cancellation in the inverse view projection. For all six homogeneous reconstructions (the two actual native hits and both endpoints of each +/-2 ULP depth interval), accumulate absolute intermediate products per component, reserve a bounded relative error in W before division, and add an Euclidean precision margin to the metric separation. The CPU reference and shared GLSL/MSL helper use the same formula. Nonfinite, nonpositive W or inadequate precision reject point history. This is a conservative engineering reserve, not a rigorous bound on arbitrary ill-conditioned matrix inversion or driver arithmetic. Exact grid history, ordinary history, strict two-ULP projected prior D32, nearest prior texel, route and owner checks remain unchanged. No new allocation, shader ABI or ray traversal.

The standard orthographic projection uses near=-200 m and far=1000 m. On a near-zero sub-millimetre chart, both D32 uncertainty and inverse-projection cancellation can exceed the physical point limit. Do not expect positive approximate accumulation from that fixture. Stage 20N2 replaces that false expectation with an explicit rejection oracle and adds a genuine perspective camera at 10 mm distance with near=4 mm, far=40 mm, same framing and independently translated eye. The native fixture checks full hits, warm/cold native HDR/D32 equality, projected prior texel and strict D32/metric agreement for every changed history pixel; the perspective case requires nonzero accumulated pixels with changed native D32. Readback orientation follows the backend render-target flip flag. The camera API and default orthographic projection are unchanged. CPU assertions cover both clip conventions, wide-range cancellation rejection and narrow perspective precision. Native acceptance remains unrun; the new assertion is not evidence that perspective accumulation already passes on Metal/Vulkan.

### Stage 20N3 — native jitter graph hit provenance

A separate experimental opt-in `AIVERSE_MACRO_SURFACE_RAY_JITTER_HISTORY=1` requires the existing graph temporal, graph history, point history, canonical PRISMA temporal/receiver and jitter opt-ins. The rigid graph proof pins the actual raster projection and NDC jitter / 2. Require a finite nonzero phase strictly inside 0.499 native texel per axis, the canonical PRISMA-owned phase and projection, a 1:1 native/output extent, no earlier jitter removal/resampling, stable immutable generation and the existing point-mapping eligibility. Exact integer-grid rows remain unjittered. A native jitter point candidate maps only another native jitter proof with the stored prior phase; ordinary and unjittered graph routes cannot map it.

Full graph hits in the dedicated native-centre replay use raw route 4 (U7.w=2), losslessly packed into the existing RGBA16F metadata tag range 193..224. On the native jitter route, the stable output slot and native raster slot share the same index, not the same physical ray. Resolve and store read the same native texel's label and D32 at its centre. Current and prior HDR use integer texel reads for route 4, not bilinear de-jittered colour mixed across graph samples. Other routes retain their existing reconstruction. The current native colour is intentionally not spatially de-jittered for those labelled graph pixels. The point route projects into the actual previous jittered projection and tests one nearest previous native texel; no second phase subtraction, same labelled owner/route, strict two-ULP projected prior D32, Stage 20N2 physical and numerical uncertainty budget, and maximum 0.25 history weight. No relaxation of tolerances and no new textures, passes, UBO size or per-pixel ray tracing. The same 32 x 80-byte array supports at most 16 point candidates after exact/ordinary priority. Camera cut, resize, missing/incompatible phase or history invalidate reuse. This is a conservative near-point heuristic; typical full-amplitude jitter or camera motion can still reject every pixel, and rejected graph pixels can shimmer. It is not complete jitter antialiasing or a true previous-ray reintersection.

`PrismaStats::macroSurfaceRayJitterHistoryMappedSources` counts CPU-admitted jitter point candidates, not GPU-accepted pixels. CPU assertions cover phase identity, disabled/mixed route rejection, exact-grid veto and all compact route-4 tags. The native perspective fixture uses a deliberately tiny 1/256-pixel Halton amplitude, matched second phases across independent warm/cold views, native HDR/D32 equality, exact packed D32/route parity, actual projected prior texel and metric/depth checks for every changed accumulated pixel, nonzero blended count and camera-cut rejection. No assertion here establishes real GPU success or general perspective/jitter acceptance. Native compilation, shader compilation, CTest, Metal/Vulkan, Studio and skill catalog NOT RUN.

### Stage 20N3a — complete native jitter frame admission and integer addressing

The Stage 20N3 implementation is retained. The canonical PRISMA owner now requires a coherent current **and previous** graph source table, matching each retained immutable graph proof to the actual projection, phase and native dimensions. Admission is limited to the full native replay (never the ordinary compact MRT path). The shader independently requires a bounded nonzero prior phase for route 4, vetoes route 3 under jitter, and checks the stable/native pixel indices match before the native sample is selected. Integer colour reads use an integer Y-flip of the raster index, not UV division after flipping. No history tolerance relaxation, ABI growth, extra pass or allocation. The existing diagnostic continues to count mapped CPU candidates only.

CPU assertions cover mismatched whole-frame proofs, mixed phases, projection/extent mismatch and sub-half-pixel index preservation. Shader-source assertions cover both phase gates and exact integer addressing. Native compile, shader compiler, CTest, GPU, Studio and catalog NOT RUN. The existing Stage 20N3 native acceptance fixture remains the GPU gate; its tiny-jitter positive assertion is not measured evidence of general jitter convergence.

### Stage 20O — bounded paired analytical graph reintersection

The first reintersection primitive accepts two explicit positive rays on one calibrated planar material chart, each with its own unwrapped base UV, physical footprint, maximum ray distance and normalized chart direction. Both rays independently run the existing scalar graph interval solver (at most 128 interval visits each). Only fully resolved, unfiltered graph fields are accepted: effective footprint <= minimum morphology scale, presentation weight exactly one, cosine >= 0.8. The same immutable program is used for both queries. Both results must be genuine bracketed positive hits, not near-contact, miss or indeterminate. Their root residual/interval diagnostics remain available.

Compare the reconstructed chart hit positions in metres without periodic wrapping, including both root interval widths and an intermediate-coordinate rounding reserve. Require normal agreement (dot >= 0.99) and separation plus reserve <= min(50 micrometres, minFeature/64). Reject periodic aliases, clipped/invalid rays, unresolved fields and inadequate numerical precision. This is a conservative near-material-point comparison, not a proof of exact mathematical equality or previous-frame visibility.

`SurfaceRayPairQuery` (64 B), `SurfaceRayPairResult` (80 B), `reintersectSurfaceRayPair` and `compileSurfaceRayPairCompute` expose a bounded CPU and generated GLSL/MSL compute adapter, at most 128 pairs per dispatch. No runtime mesh, texture, history allocation or PRISMA path added. The caller must still supply certified same-chart/primitive identity and actual previous raster ray, and validate prior native hit/depth and visibility before any history can be consumed. Stage 20N history paths remain unchanged.

CPU tests and the existing physical Texture Graph Metal/Vulkan RHI fixture exercise independently directed constant-field and real procedural grain rays, periodic alias, clipped roots, invalid/filtered input and precision rejection. The GPU fixture runs the actual paired compute program and requires bracketed roots and nonzero matches. Native build, GPU dispatch, CTest, Studio and catalog NOT RUN.

### Stage 20O1 — uploaded planar chart provenance and native-ray reference consumer

Experimental `AIVERSE_MACRO_SURFACE_RAY_REINTERSECTION=1` is read at the original model geometry upload and at selected receiver publication. After the actual VB/IB upload succeeds, capture a bounded model-owned immutable catalog (at most 32 charts, 256 mesh/primitive visits) of exact affine metric charts containing one triangle or two edge-sharing triangles. Retain the local basis, unwrapped UV corners, exact primitive/index range, geometry revision and uploaded buffer identity; no copy of model vertex/index arrays, GPU allocation or Model lifetime pin. Reject nonplanar, degenerate, overlapping/disjoint triangles, nonconstant normals, incompatible metric, nonidentity UV transform, deformed/skinned/morphed/portable or selected-LOD ranges that cannot be certified. Geometry revision invalidates the catalog. Only a selected opaque graph draw with matching exact upload range can attach the aliased immutable chart and program to its existing receiver proof. Turning on the flag after upload cannot fabricate a missing chart.

The CPU reference consumer reconstructs each actual native pixel ray from that frame's raster projection and rigid pose (including a certified jittered projection), intersects the physical chart plane, verifies an interior 3x3 neighbourhood of one triangle, and bounds the footprint from its adjacent native sites. It rejects poor inverse-projection precision, clipped or unsupported rays. Reproject the current actual D32 hit to select the prior native texel; independently validate the previous full-hit route and owner, same immutable program/chart and stable receiver identity. Re-run both analytic interval searches, compare unwrapped metric roots with reconstruction reserves, and verify each computed root against that frame's actual D32 within two ULPs. Prior root depth is compared to actual prior native depth, not the projected depth of the current ray. This is a conservative planar reference, not a general mesh/visibility proof or exact material-point equality.

The production renderer publishes provenance only. PRISMA temporal colour mapping still uses Stage 20N; the paired reference does not authorize or change a production colour blend. No production CPU readback, new GPU pass, per-pixel allocation or automatic graph reintersection in this stage. CPU synthetic assertions cover geometry validation, source/range identity, independent perspective projections, actual candidate selection and wrong owner/depth/route rejection. The existing native Metal/Vulkan material fixture enables capture at upload and tests a bounded set of real narrow-perspective current/prior hit samples, including prior fallback rejection. Native compile, CTest, shader compiler, physical GPU and catalog NOT RUN.

### Stage 20O2 — bounded production PRISMA paired planar reintersection

Separate experimental `AIVERSE_MACRO_SURFACE_RAY_REINTERSECTION_RESOLVE=1` requires the Stage 20O1 chart capture flag at model upload, existing labelled graph/point history and canonical native receiver replay. It upgrades at most one already admitted graph point mapping per view to an immutable graph-specialized PRISMA fragment pipeline. Existing exact-grid, ordinary and other point rows remain unchanged. Current and prior sources must share the exact uploaded chart/program, buffer/range generations and stable receiver identity. The selected point row is checked against its actual previous projection. This is native-resolution 1:1 only; existing native jitter admission may supply route 4, while route 3 stays unjittered.

The graph-specific fragment helper reconstructs both actual raster rays from the selected local projection/inverse matrices, validates an interior 3x3 neighbourhood of one triangle, checks physical footprint and precision, and runs both existing bounded analytic interval searches. It consumes only a previous native texel with the already validated mapped owner and full graph-hit route. The two independent computed roots must agree in unwrapped physical material coordinates, including reconstruction reserves and normal/interval tests. Each computed depth is checked against its OWN actual native D32 within two ULPs. Do not compare prior D32 against projected current D32 as a substitute for reintersection. History weight remains capped at 0.25. Any rejected or unscheduled pixel of the selected source remains current-only rather than falling back to approximate point matching. Other receivers retain their existing history rules.

Budget: at most 2048 candidate sites per view per resolve, selected by deterministic integer raster stride; at most 524288 analytic interval visits per view in the worst case, not measured GPU time. This sparse experimental policy is not full-coverage TAA. At most four immutable graph PSOs per Prisma lifetime (failed variants also occupy slots), with a 512 KiB generated-source cap per specialization and existing GPU-idle shutdown ownership. If compilation/admission fails after selecting a paired row, disable that row instead of silently reusing approximate history. Reuse existing canonical colour/depth/packed metadata textures and pass; the specialized UBO adds 27 vec4 (432 B) within the 4096-byte budget. No additional render target, readback, mesh or history texture in production. Stats count a successfully encoded paired source and an upper bound on scheduled sites, NOT GPU-accepted pixels.

CPU/source assertions cover admission, uniform order, site cap, stale/mismatched rows, disabled-row fallback and independent root-depth shader gates. Native Metal/Vulkan material fixture authors a narrow-perspective warm/cold test using the real production specialization, checks actual HDR/D32 invariance and validates every changed history pixel against the independently reconstructed current/prior native roots and integer site budget. Require nonzero changed pixels and cut rejection. Native jitter production-pair acceptance is still open; the source path reuses its existing certified grid but only the unjittered paired fixture is added here. Compile, native GPU, CTest, catalog and performance measurements NOT RUN.

### Stage 20O3 — exact integer native graph history and paired jitter fixture

Both labelled graph routes fetch prior canonical HDR and packed D32/owner with the same bounded integer storage index (including backend Y flip). Route 4 fetches current raw receiver metadata by its native integer slot; current depth is sampled at that texel centre using the existing nearest depth target. Ordinary history sampling is unchanged. The paired plan validates the auxiliary inverse mapping and empty auxiliary owner tag as well as the forward projection, and binds expected route and native height in previously reserved metric lanes. The specialized shader checks the route, native extent and integer index before scheduling a pair; a selected invalid or unscheduled site remains current-only. No new render target, uniform bytes, persistent allocations, or site/program cap.

CPU/source checks cover both phases, wrong current/prior phase, mixed grid, stale auxiliary mapping and exact graph texture fetches. The shared native Metal/Vulkan material fixture adds independent warm/cold real Halton phase views, checks current HDR/D32 and exact route-4 slots, and requires every changed history pixel to pass the independent paired-root oracle and site cap. Positive accumulation, disabled/re-enabled proof rejection and camera cut are mandatory. Native shader compilation, CTest, GPU performance and catalog NOT RUN. The sparse single-source policy remains experimental; nonplanar charts, thin/masked/transmitting surfaces, and LumaWeave remain open.

### Stage 20O4 — rotating adaptive paired planar site budget

Separate opt-in `AIVERSE_MACRO_SURFACE_RAY_REINTERSECTION_ADAPTIVE=1` extends the existing experimental paired resolve without changing fixed-mode behavior. The bounded schedule uses a row-wise cyclic shear (13 pixels per row) and rotates the residue modulo the current stride after an encoded paired resolve. Each phase has an exact CPU-computable upper bound; at constant stride the disjoint phases cover the whole native extent. This is coverage over repeated resolves, not guaranteed accepted history or full-resolution TAA. Unscheduled, rejected and fallback sites remain current-only. The phase uses reserved `pairN.w`; no new UBO bytes or textures. Existing chart, owner, depth and paired-root validation remain mandatory.

The camera-owned governor starts at 2048 candidates, with 512/1024/2048/4096/8192 caps. It consumes only distinct completed per-view timing samples from the existing host (nonzero fence, at most eight completed fences old). First observation/target change baselines the sequence; above 105% of the authored TemporalResolve target halves the cap; three distinct samples at or below 75% double it. Deadband clears the growth streak. Missing/stale timing revokes above-baseline capacity without increasing a previously reduced cap. Camera cut, history retirement/resize, or disabling the adaptive flag resets state. The independent receiver-replay pressure/memory veto still wins. The maximum is 8192 candidate sites, at most 2097152 paired interval visits assuming the existing 256-visit bound per pair, not measured GPU duration. One source and four PSOs remain the limits. No new GPU timing query, extra memory allocation, CPU/FPS proxy or resolve-only timing claim.

New stats expose the encoded cap, stride, phase code, adaptive flag and newly consumed whole-view GPU timing. CPU tests exercise exact per-phase inventory, disjoint full-cycle coverage, ceilings, stale/duplicate timing, independent view governors and target reset. The shared Metal/Vulkan fixture injects synthetic scoped pressure at real completed fences, requires baseline/expanded/reduced encoded caps, checks every changed expanded-history pixel against the rotating schedule and both native roots, and verifies camera-cut reset. Native compilation, GPU execution, measured timing and catalog NOT RUN.

### Stage 20O5 — two independent paired planar graph sources, one view budget

Separate opt-in `AIVERSE_MACRO_SURFACE_RAY_REINTERSECTION_MULTI=1` selects up to two already certified point-history rows in a single native-resolution PRISMA pass. Candidates rank by the viewport-clipped projected base-chart AABB, tie-breaking by current owner. This is a ranking proxy, NOT measured visible/displaced coverage, and does not authorize history. Both graph slots consume the same fixed or rotating adaptive schedule; the shader's mutually exclusive current/prior owner branches permit at most ONE pair per scheduled native pixel. Visible materials therefore share work according to the actual labelled native pixels that pass the existing gates, not two independent caps. Occluded charts can still rank highly; no occlusion oracle, guaranteed per-material quota, or full-screen acceptance claim.

The two program closures can be distinct. A dual PSO shares graph-independent morphology functions, namespaces the second graph and planar helpers, and uses an exact length-prefixed ordered key. Canonical specialization order reduces PSO churn. The existing four-entry cache (including failed variants) and total 512 KiB source cap remain shared. Dual UBO is 3632 B (432 B more than single), still under 4096 B; if the device cannot support it, select only one chart. No extra pass, texture, history object, GPU readback, or timer. When multi mode is on, excess or uncertified point rows are current-only; exact-grid and ordinary rows retain their previous rules. Failed dual specialization disables both selected point rows, never approximate fallback. Fixed/adaptive candidate caps remain 2048/8192 globally, not per graph.

New CPU assertions cover rank/exclusion, shared schedules, excess-row veto, dual UBO field ordering and generated shader identifier isolation. The shared native Metal/Vulkan fixture uploads two distinct material graphs and adjacent rigid charts, requires positive accumulation for BOTH with an independently reconstructed prior/current D32 root oracle for every changed pixel, and checks their combined work against the single view cap. Native compilation, shader compilation, physical GPU, CTest, catalog, and real GPU timings NOT RUN.

### Stage 20P1 — bounded indexed triangle-patch reference on nonplanar geometry

Opt-in `AIVERSE_MACRO_SURFACE_RAY_TRIANGLE_REPLAY=1` together with the existing upload certificate flag captures a complete indexed primitive of up to 16 affine, physically calibrated triangles (128 faces total per model, existing 256 primitive visits). Planar certificates remain first priority. Each face retains its own original unwrapped UVs, local metric frame, vertex normals and exact index subrange. The immutable patch is aliased from the existing upload catalog only for the actual selected VB/IB, range, geometry generation and material program metric. No partial patch on overflow, degeneracy, nonorthogonal charts or unsupported deformation/UV transforms. Existing catalog invalidation handles geometry revisions.

The new CPU reference reconstructs the actual mesh-space raster ray, requires a unique face at all nine native sample centres, rejects expanded edge uncertainty, overlapping/parallel competitors and cross-face reuse, and checks interpolated smooth normals against the existing native .995 normal-alignment gate. It then uses the existing bounded per-face analytical root search in both frames, independently projects each hit and checks actual native D32 within two ULPs and native raster coordinates. This is a conservative reference for piecewise-planar tessellated surfaces, not continuous curved-surface intersection, arbitrary UV stretch, skinning, or a full-mesh acceleration structure. No new GPU ABI, buffer, pass or change to production paired history. Existing point/grid history policies are unchanged; no new triangle colour reuse is authorized.

CPU assertions author a folded two-face metric quad with shared smoothed normals and verify independent synthetic roots on both faces, seams, ambiguous geometry, stale patch and wrong owner/depth. Shared native Metal/Vulkan fixture uploads the folded quad, consumes actual direct graph D32/packed owner samples, and requires positive reference matches on both faces with production point/paired history disabled. Full compile, native shader/device tests, CTest, catalog and GPU timing NOT RUN. Production triangle selection/resolve and broader mesh coverage remain next.

### Stage 20P2 — production paired reintersection on a complete one/two-face patch

A separate experimental `AIVERSE_MACRO_SURFACE_RAY_TRIANGLE_RESOLVE=1` requires existing labelled point history, native receiver replay, paired resolve and the upload-time triangle certificate. At most one complete triangle patch with one or two faces is selected, before the planar candidates. Larger captured patches (up to 16 faces in the CPU reference) are never truncated. A selected triangle patch uses its own graph PSO, exact forward and auxiliary inverse mapping rows, current/prior local raster matrices, and the original per-face affine charts and smooth normals. If no triangle is eligible, existing planar admission is used. In triangle mode any point row without a selected paired plan is current-only; ordinary and exact-grid rows retain their existing priority. Failure to compile/admit a selected specialization disables its point row. A failed native local resolve cannot fall back to whole-view macro history in triangle mode.

The fragment shader reconstructs each actual ray and tests BOTH face competitors at all nine native sample centres in each frame. Ambiguity, expanded seams, grazing/parallel competitors, poor precision or smooth normal alignment below .995 reject the sample. The same unique face must own both neighbourhoods; re-run both analytic roots, propagate incidence-conditioned reserves, reject displaced UV outside that face, and check both actual D32 depths independently within the existing two-ULP gate. Existing owner, route, integer texel, site schedule and .25 history weight are reused. The two-face path performs at most 36 competitor tests and 18 additional planar-base reconstructions per scheduled site before the existing two 128-visit interval searches; not measured GPU time. No additional pass, texture, history or readback. UBO adds 13 vec4 (208 B) to the single planar variant, total 3408 B; four existing cached PSO slots and 512 KiB source cap remain shared. Fixed/adaptive site cap remains 2048/8192. Dual planar and triangle PSOs are mutually exclusive in this stage. Triangle face count stats are encoded scope, not accepted pixels.

CPU/source tests author complete patch admission, stale auxiliary rejection, refusal to truncate larger patches, UBO layout and shader predicates. The existing folded native Metal/Vulkan fixture now adds a warm/cold production history comparison requiring nonzero independently validated history on BOTH faces, combined site cap, current HDR/D32 parity, and cut rejection. Full compile, native shader/device tests, CTest, catalog and GPU timing NOT RUN. This is bounded piecewise-planar rigid geometry, not arbitrary mesh or continuous curvature support; larger patches, general UV stretch, deformation, cross-face reuse and thin/masked/transmitting receivers remain open.

### Stage 20P3 — complete 3..16-face GPU replay with compact active rows

Additional opt-in `AIVERSE_MACRO_SURFACE_RAY_TRIANGLE_LARGE_RESOLVE=1` extends the existing triangle resolve to complete certified patches of 3..16 faces; the 1/2-face variant stays unchanged. All face charts and original smooth normals fit in a fixed 3856-byte UBO: 13 temporal vec4, 8 active mapping rows (40 vec4), existing 27-vec4 paired prefix, and 161 vec4 for count and sixteen complete faces. Compress the existing mapping inventory without separating a point row from its inverse or dropping ordinary/exact-grid rows. If more than eight active mapping slots are needed, disable the selected large-patch point row and retain the other mappings in the existing full receiver variant. Uncertified/excess point rows remain current-only. A device below the large UBO limit uses the existing 1/2-face admission. No GPU texture/buffer allocation, new pass or readback. A distinct large-graph PSO uses the same bounded four-entry cache and 512 KiB source cap.

The large fragment predicate reconstructs each of the nine native rays once per frame, checking all competing faces with incidence-conditioned uncertainty, expanded-edge, normal and projection gates. The winning base sample is retained for footprint and graph direction, eliminating the extra nine planar-base reconstructions per frame of the two-face algorithm. This is a reduced reconstruction count, not measured speedup or a BVH. Require all nine neighbours and both frames to have the same unique face, independently trace both roots, reject displaced edge crossings, and verify both actual D32 depths. No heuristic skipping of parallel/uncertain competitors. Early veto on ambiguity or incompatible neighbours. Up to 18*faces competitor checks per site. The additional hard ceiling is 294912 competitor tests per view; clamp the fixed/adaptive candidate cap to floor(16384/faces), so a full 16-face patch has at most 1024 sites (512 when governor lowers it). Stats report an encoded conservative test upper bound, not GPU-accepted pixels or measured time.

CPU/source assertions cover complete 16-face metric geometry, packing, active-row compaction and overflow, field order, shader source and cap invariants. Shared Metal/Vulkan fixture uploads a bent 4x2 grid, requires the two-face route to reject it, then verifies production large-patch history against the independent CPU native-root oracle, including nonzero blends beyond face index 1, exact native HDR/D32 and cut rejection. Full engine compile, physical GPU, native shader compiler, CTest, catalog and measured performance NOT RUN. This is a bounded affine, rigid, piecewise-planar patch, not arbitrary triangulated mesh, continuous curvature, cross-face reuse or general UV deformation support.

### Stage 20P4a — complete virtual triangle certificate and GPU-ready BVH page

The opt-in `AIVERSE_MACRO_SURFACE_RAY_TRIANGLE_VIRTUAL_CAPTURE=1` extends the upload-time triangle catalog to 128 complete affine faces per primitive and 512 per model. The default certificate limit remains sixteen. The new CPU builder expands physical metric triangle halfplanes by 50 micrometres, maps them via the dual chart basis, outward rounds bounds, and builds deterministic median-split stackless nodes with escape indices. The infinite-line cross-product broad phase has no near-parallel division. Page ABI: nearest RGBA32F data, 64 columns, up to 28 rows (28672 bytes), two header texels, ten per original face, two per BVH node. Exact face identities, smooth normals and global incidence/metric metadata retained; malformed charts and unsupported conditioning fail packing.

Standalone C++20 tests (pure CPU core) ran on Linux: 512 layouts, 32768 traversal queries against exhaustive leaf-box tests, 528384 points inside expanded triangles, PASS. Engine page packing assertions authored, not run. No production GPU page upload, new shader or history authorization in this substage; existing 16-face GPU admission remains unchanged. GPU traversal needs an explicit all-face uncertainty guard, bounded complete traversal, page lifetime/fence ownership and native root oracle before use. STRATA requires exact selected sidecar index/generation provenance, not a copied source certificate. No full engine, native Metal/Vulkan, catalog or CTest claim.

### Stage 20P4b — guarded virtual-page GPU resolve

Additional runtime opt-in `AIVERSE_MACRO_SURFACE_RAY_TRIANGLE_VIRTUAL_RESOLVE=1` (together with virtual capture, triangle replay, triangle resolve and existing paired-history flags) enables the 3..128-face page in PRISMA. One immutable RGBA32F sampled texture, full 32-row receiver mapping, 3216-byte UBO. Eight weak-certificate page slots; reuse exact shared ownership and replace only after a completed covering fence. Memory diagnostics count known page bytes. Two extra bounded virtual PSO entries; existing four nonvirtual entries retained. No additional pass, per-frame page mutation or readback. Unsupported texture/UBO, page packing, slot, PSO or admission failure vetoes the selected point row rather than approximating it.

Native traversal checks a global all-face positive incidence bound and finite conservative plane-position/edge-reserve domain before any BVH skip. The fixed 50-micrometre expanded bounds plus arithmetic slack are an engineering precision guard, not a rigorous floating-point proof. Every visited face retains the seam, normal and projection tests. At most 64 nodes and 16 candidate faces per raster ray, incomplete traversal always rejects. Same unique face at all nine rays in each frame, two independent graph roots, both actual D32 and displaced edge checks remain mandatory. At most 1024 candidate sites, 1179648 node checks and 294912 candidate-face checks in the worst case; these are encoded ceilings, not measured GPU timing. Native shaders and GPU tests NOT RUN; the existing CPU core is the only executed verification so far. STRATA exact selected-index proof bridge and unrestricted geometry remain open.

### Stage 20P5a — exact STRATA cluster provenance and residency publication

Opt-in `AIVERSE_MACRO_SURFACE_RAY_STRATA_REPLAY=1` together with the existing upload certificate flag captures original oriented vertex triples and metric facets before the CPU mesh is released. The additional bounded source inventory supports up to 2048 complete affine faces per primitive and 4096 per model, including primitives that exceed one 128-face virtual page. It is not directly a replay patch. At PortableSource staging, match each complete candidate cluster's actual asset index triples to unique source faces (cyclic rotations allowed; reversed winding, unknown/generated triangles, degenerate and ambiguous/duplicate faces rejected). Preserve original charts/normals, label the certificate by logical cluster index range. Up to 1024 primitive/node visits, 4096 certified faces per staged source and 128 faces per selected node. No approximation by cluster bounds, counts or hashes. Optional proof failure leaves ordinary STRATA rendering unchanged.

Publish only the selected unmerged, noncompacted CPU frontier after its actual GPU span is selected, using a private alias catalog with the exact source proof/revisions, VB/IB, base and selected range. At most 128 published records per alias. Streaming uses the in-memory immutable index asset; revoke all previous alias residency epochs before every update (including unchanged/failed updates), with fresh preparation required for a live certificate. Old CPU patches remain immutable but cannot authorize a stale current draw. The exact current source generation and device are rechecked on inspection. Disk-backed indices, GPU indirect cuts, merged/compacted alias cuts and arbitrary simplified triangles are intentionally not authorized. No new GPU allocations or writes; stage diagnostics report CPU certificates/faces, not actual raster coverage.

This substage exposes the exact selected-node proof for the next paired-history consumer. Renderer3D/PRISMA history admission remains unchanged, including current-only portable/GPU receiver policy. GeometryScene alias reuse, stable entity identity, multi-cluster temporal scheduling and exact disk-upload evidence remain open. Standalone C++20 index lookup test PASS (6144 cases, 132096 matched faces plus explicit duplicate/overflow/degenerate checks). Full engine and native GPU, catalog and CTest NOT RUN.

### Stage 20P5b — strict paired temporal history on CPU-selected STRATA clusters

New runtime opt-in `AIVERSE_MACRO_SURFACE_RAY_STRATA_TEMPORAL=1` requires the existing STRATA upload/staging flag, paired point/triangle flags, native temporal graph/history, and complete native receiver replay. It does not activate ordinary motion or persistent GPU scene caches. `ModelDraw::macroReceiverPersistentId` is a separate stable instance identity; leave ordinary persistentId/static cache off for this route. GeometryScene issues process-unique per-instance IDs and freshly prepares unmerged, noncompacted, nonpartial certified CPU aliases instead of hash-sharing old plans. This is intentionally opt-in and may cost CPU preparation/batching performance. Existing merged/compacted, disk-backed, GPU-selected and indirect STRATA paths remain outside the new history contract.

PortableSource publishes exact selected resident ranges for all bounded alias records. Neighbours whose face inventory could not be certified are current-frame-only blockers, not history sources. Renderer3D revalidates the live device/source/residency epoch, actual command VB/IB/first/count/base and material binding before publishing immutable paired-only cluster proof. The logical receiver namespace is the exact shared-owned staged node patch, not alias address, draw ordinal, physical index handle or stream offset. Preserve graph generation, entity/node, original source/material revision, base vertex and count checks. Both current and previous proofs must refer to the same exact patch owner; a new cluster, stage, source generation or different instance never matches. Relocated resident index buffers may match only through this proof. No exact-grid or approximate history for this domain. PRISMA drops any provisional STRATA point row not selected by the strict triangle plan, including flag/PSO/page failure. Actual native owner, independent D32, same-face interior/edge gates, existing sparse global site cap and .25 history weight still apply. The canonical fallback stays vetoed even if native replay fails. At most one triangle source per view (existing limit), not simultaneous history for all clusters. No new GPU allocations or extra passes relative to the existing native replay and paired resolve.

Executed standalone C++20 range/ownership policy test: 262144 combinations PASS, including relocated buffers, copied patches and distinct shared owners at the same raw address. Exact tested blobs checked after commit. Authored engine CPU assertions for stable logical keys, relocation, different cluster/entity and unselected-row veto. Shared Metal/Vulkan native acceptance fixture builds a real two-root/four-triangle metric asset, stages actual streaming residency, promotes two children while retaining the other root, checks old alias revocation, actual IB replacement and ordinal shift, and requires positive bounded accumulation only for the unchanged root. Every changed native pixel must pass the independent CPU paired-root oracle and native HDR/D32 parity; separate instance and runtime disable must reject history. Native fixture and full engine compile, physical GPU, CTest, catalog and real performance NOT RUN.

### Verification on the graph integration candidate

In the d8562909b candidate checkout the pooled Metal material fixture passed on macOS in 181.03 seconds. An earlier four-test run passed macro_material and macro_scene and aborted both Metal fixtures. The subsequent pooled result is logged in $BUILD_VOLUME/AIVERSE-builds/pr275-gallery-acceptance/focus-dither.log. Repeat both fixtures on the combined publication tree. The standalone tests exercised 32,768 virtual BVH traversals and 262,144 STRATA ownership cases. [Recorded commands and results](evidence/macro-virtual-128-strata-owner-20261202.json)
