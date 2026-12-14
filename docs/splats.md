# Gaussian splat scenes (4.2.0)

Scenes from scans: capture a place with a phone, train or export a 3D Gaussian splat file in any
common scanner or trainer, and place the photoreal scan in a scene next to ordinary models,
characters, lights and shadows. Roadmap item `gaussian-splat-scenes` (system "Render and
materials", target 4.2.0); feature manifest `docs/features/gaussian-splat-scenes.json`.

Splats are presentation data. They never feed authoritative ECS state, so all splat maths is
float in both numeric modes, and GPU twins are checked against the CPU reference by tolerance.

## Status

| Stage | Content | State |
|---|---|---|
| G0 | Roadmap item, plan, manifest, this document | done |
| G1 | `SplatCloud`, importers for `.ply`, `.splat`, `.spz` | done (CPU, tests) |
| G2 | Projection (EWA) + depth keys, CPU reference and GPU twin; sort via `GpuRadixSort` | done (Vulkan, GLES parity; Metal not run) |
| G3 | Splat draw in `Renderer3D::drawCustom` (GPU path + CPU path for devices without compute, e.g. WebGL2) | done (Vulkan, GLES pixels; Renderer3D frame on Vulkan; Metal not run) |
| G4 | Chunks (256 splats, Morton order, importance inside), chunk frustum culling and LOD in the projection twin, `.aspl` format, `splatconv` | done except streaming (Vulkan, GLES; Metal not run) |
| G5 | `SplatScene` component, map document, game client draw, MCP `splat_*`, Studio **Scans** window, skill `aiverse-splats`, demo `demos/splat-scene` | done (Linux client frame on Vulkan; Studio window typechecked, not captured) |
| G6 | Depth from alpha, proxy surface (height grid + mesh, GPU twin), light probe from a scan (L1 SH, GPU twin), MCP `splat_proxy` / `splat_light`; mesh shadows on scans still open | depth, proxy, light done (Vulkan, GLES; Metal not run) |
| G7 | glTF `KHR_gaussian_splatting`, crop / cleanup / align tools, capture guide | planned |
| G8 | Example scene, web demo, Mac/Android measurements, devlog | planned |

## Data model

`engine/render/splat/SplatCloud.h` (target `aiverse_splat`). One structure-of-arrays cloud in
engine space (right-handed, +Y up, -Z forward, metres; "RUB"):

| Array | Per splat | Meaning |
|---|---|---|
| `position` | 3 floats | centre |
| `scale` | 3 floats | linear standard deviation along the local axes (files store log scale) |
| `rotation` | 4 floats | unit quaternion `(x, y, z, w)`, `w >= 0` |
| `opacity` | 1 float | in [0, 1], after the sigmoid |
| `shDc` | 3 floats | raw degree-0 SH coefficient; base colour = `0.5 + 0.2820948 * dc` |
| `shRest` | 3 x (1..15) floats | higher SH bands, coefficient-major with RGB inner, 3DGS basis order |

`evalSplatSh` evaluates the view-dependent colour (CPU reference for the projection twin).
`reflectAxes` converts between axis frames of the standard family (diagonal flips): positions
`M p`, quaternion vector part `det(M) M v`, SH coefficients by basis parity (same table as the SPZ
reference loader).

## Import

`engine/render/splat/SplatImport.h`:

```cpp
#include "engine/render/splat/SplatImport.h"
using namespace aiverse::render::splat;
SplatImportResult r = importSplats("room.spz", bytes);   // std::span<const uint8_t>
if (!r.ok) log(r.error);
const SplatCloud& cloud = r.cloud;                      // engine space, invalid splats removed
```

| Format | Detection | Source frame | Notes |
|---|---|---|---|
| `.ply` (3DGS) | `ply` magic + `f_dc_0` or `scale_0`/`rot_0`/`opacity` | RDF | ASCII, binary LE/BE; any scalar property types; SH degree 0-3 from `f_rest_*`; `red/green/blue` accepted instead of `f_dc_*` |
| `.splat` | extension, size multiple of 32 | RDF | 32 bytes per splat, 8-bit colour/opacity/rotation |
| `.spz` v1-3 | gzip magic | RUB | single gzip stream (inflated by the static stb copy in `SplatSpz.cpp`) |
| `.spz` v4 | `NGSP` magic | RUB | one zstd frame per attribute stream (runtime zstd decoder); SH degree 4 cut to 3; extensions ignored with a warning |

A mesh `.ply` (no Gaussian properties) is not a splat file: `detectSplatFormat` returns
`Unknown` and the model importer keeps handling it. Compressed (chunked) PLY from SuperSplat is
refused with a readable error until G7. Options: `convertToEngineAxes`, `maxShDegree`,
`dropInvalid`, `maxSplats` (hostile-header guard, default 2^26).

## GPU twins

| Id | CPU reference | GPU twin | Check |
|---|---|---|---|
| import / decode | `SplatImport.cpp`, `SplatSpz.cpp` | — | outside the twin rule (file I/O) |
| `render.splat_project` (G2) | `SplatProject.h` | `GpuSplatProject.h` | Tolerance |
| gather (G3) | `gatherSplatsCpu` (`SplatRender.h`) | gather kernel in `GpuSplatProject.h` (same catalog row) | BitExact (permutation) |
| draw (G3) | `rasterizeSplatsCpu` (`SplatRender.h`) | `SplatRenderer.h` vertex/fragment shaders | Tolerance: PSNR >= 40 dB, <= 0.1% pixels off by more than 32 |
| sort (G2) | `std::stable_sort` of (key, index) in `projectAndSortSplatsCpu` | `engine/spatial/GpuRadixSort.h` (`spatial.radix_sort`) | BitExact on equal keys |
| chunk culling + LOD (G4) | `projectSplatCpu` (chunked layout) | same kernel, `render.splat_project` | Tolerance (identical on lavapipe/llvmpipe); culling is conservative: never drops a splat the per-splat test keeps |
| `render.splat_chunk_order` (G4) | `SplatChunks.h` | — | Exempt: built once per cloud at load or conversion (rare, load-time code) |
| `.aspl` read/write (G4) | `SplatAspl.cpp` | — | outside the twin rule (file I/O) |
| depth from alpha (G6) | `splatAlphaDepthCpu` (`SplatRender.h`) | `SplatRenderer.h` depth pass (colour writes off) | Tolerance: probe-quad image PSNR >= 30 dB, <= 0.5% pixels off by more than 32 |
| `render.splat_proxy` (G6) | `SplatProxy.h` | `GpuSplatProxy.h` | Tolerance (baked data): counts identical, tops within 1 mm, <= 0.1% cells off; identical on lavapipe/llvmpipe |
| proxy mesh (G6) | `splatProxyMesh` (`SplatProxy.h`) | — | outside the twin rule (O(cells) output formatting) |
| `render.splat_light` (G6) | `SplatLight.h` (lanes) | `GpuSplatLight.h` | Tolerance (baked data): every coefficient within 1e-4 of the largest; identical on lavapipe/llvmpipe |

## Projection and sorting (G2)

`SplatProject.h` (CPU reference) and `GpuSplatProject.h` (GPU twin, one shader body for Metal and
portable GLSL) compute per splat, for one view: the view-space position, the 3D covariance from
scale and rotation, the EWA 2D conic with the reference 0.3 px^2 dilation (and the mip-splatting
opacity compensation when the cloud is flagged antialiased), a 3-sigma screen radius, the SH colour
for the object-space view direction, and a 16-bit back-to-front depth key over the depth range of the
cloud bounds. Culled splats (behind the near distance, off screen, alpha below 1/255, degenerate)
get key `0xffff` and radius 0, so a stable 16-bit radix sort puts them last and the renderer can draw
all instances without compaction.

| Buffer | Layout |
|---|---|
| records | `SplatGpuRecord` 64 B: position + opacity, scale, quaternion, DC |
| sh | rest SH floats, `info.z` per splat |
| projected | `SplatProjected` 32 B: centre (px, origin lower-left), conic a/b/c, view depth, radius, RGBA8 |
| keys | `SplatSortKey` (key, index), ping-pong for `GpuRadixSort` |

Tolerance (enforced by `splat_gpu_*`): visibility and keys may differ for at most 0.1% of splats
(keys by one step), colour bytes by one for at most 1%, radius by one pixel, centre and depth within a
relative 1e-4 / 1e-5, conic within 1e-3. On lavapipe and llvmpipe the results are identical to the CPU.

## Drawing (G3)

`engine/render/splat/SplatRenderer.h` (header only, any backend) and `SplatRenderer3D.h` (Renderer3D glue):

```cpp
#include "engine/render/splat/SplatRenderer3D.h"
using namespace aiverse::render::splat;
SplatRenderer splats;           splats.init(device);
SplatDrawInstance room;         splats.upload(room, importResult.cloud);
// every frame, after renderer.beginScene(...) and before renderer.render(...):
drawSplats(renderer, splats, room, entityWorldMatrix);
```

Per frame, outside passes: projection + 16-bit depth sort (GPU twin, or the CPU reference when the
device has no compute or no storage-buffer-to-texture copy: WebGL2, old GLES), a gather into
back-to-front order, and an upload into an RGBA32F texture (4096 texels wide, two texels per splat,
up to 16.7 M splats per instance). In the main pass (`drawCustom`: after opaque and translucent meshes,
before PRISMA): one instanced draw of screen-aligned quads, centre +- radius pixels, the conic
evaluated per fragment from the pixel offset, `alpha = min(0.99, opacity * exp(power))`, fragments
under 1/255 discarded, premultiplied "over" blending, depth test on (meshes occlude the scan), no
depth write. The quad centre goes through the frame's own projection matrix, so TAA jitter and lens
shift follow the scene. Colour: SH output is display-referred; the HDR pass decodes it from sRGB
(`AIVERSE_HDR`), the LDR pass writes it as is. Orthographic views are refused (later stage).
The CPU copy of the records is dropped on the GPU path unless `upload(..., keepCpuCopy = true)`.
Known limits until G4/G6: every splat is drawn as an instance (culled ones are degenerate), the scan
writes no depth (meshes behind a scan are not hidden by it), no shadows on or from scans.

## Chunks, culling and LOD (G4)

`SplatChunks.h` puts the cloud in draw order once per cloud (`SplatRenderer::upload`, or the writer of
`.aspl`): Morton order of the centres in chunks of 256 splats, inside each chunk the most important
splats first (opacity x area of the two largest axes). Each chunk keeps a bounding sphere over its
splats' 3-sigma extent. The record buffer holds the splats, then one record per chunk (sphere, count).

Per view, inside the projection twin (flag bit 1 of `SplatViewParams::info.w`): a chunk whose sphere
is behind the near distance or outside a side plane of the frustum draws nothing; a visible chunk draws
`clamp(ceil(lodBias x pixel radius^2), 16, count)` of its splats (an importance prefix). Culled splats
get the culled key, so the sort and the draw are unchanged. Chunk culling is conservative: tests check
that, with LOD off, the visible set equals the plain layout's. `SplatRenderer::setLodBias` (default 1:
a chunk keeps everything once its sphere is 16 px in radius; <= 0 disables LOD). On the test scan seen
from 40 m, bias 1 draws 37% of the splats at 38 dB PSNR against all of them; up close it draws all.
Not yet: compaction of culled splats before the sort (the radix sort still runs over every splat),
streaming of chunks from disk.

## `.aspl` format and `splatconv` (G4)

`SplatAspl.h`: engine axes, chunk draw order, chunk table up front, then quantised streams (positions
16 bit in the chunk box, log scales 8 bit in the chunk range, opacity 8 bit, rotation smallest-three
10 bit, SH DC 16 bit, SH rest 8 bit), zstd over the payload in host builds (runtime builds read it,
write uncompressed). About 20 bytes per splat plus 1 byte per SH coefficient before zstd; the importer
returns the chunk table (`SplatImportResult::chunks`) so `SplatRenderer::upload(inst, cloud, false,
&result.chunks)` skips the reorder.

```sh
"$BUILD_ROOT/splatconv" room.ply            # -> room.aspl
"$BUILD_ROOT/splatconv" room.spz out.aspl --max-sh 1 --json
```

## Scenes with scans (G5)

A scan placed in a scene is an Entity with the ECS component `SplatScene` (`SplatComponents.h`, schema
`aiverse.splat.scene` v1: content-relative path, offset in millimetres, yaw/pitch/roll in millidegrees, scale and
LOD bias in permille, visible). Maps and Studio author it as the placed object's `components.SplatScene`
(`SplatSceneDocument.h`); only `path` is required, and absolute paths, `..` and drive letters are refused:

```json
{"type": "scan", "pos": [10, 7], "facing": 90, "components": {"SplatScene": {
  "path": "scans/garden.aspl", "offset": [0, 0, 0], "rotation": [0, 0, 0], "scale": 1, "lodBias": 1}}}
```

`GameCore::setupMap` registers the component when a map uses it. The game client (`apps/client/ClientSplats.cpp`)
reads each scan once per path off the frame thread (in the frame on the web), uploads one `SplatDrawInstance` per
entity with the file's chunk table, and draws it every frame between `beginScene` and `render` with the entity
transform (position, facing) times `splatSceneLocal`. Splats stay presentation: no system reads them.
The per-entity GPU state is ECS data in a presentation World owned by the client (`SplatViewSource` links the
simulation entity and the scan path, `SplatViewGpu` holds the draw instance), never in the simulation World (rollback
copies its pools) and never in a map keyed by entity. Three systems with declared `SystemAccess` run per frame:
`client.splats.retire`, `client.splats.spawn` and `client.splats.draw`; Debug builds audit their writes.

MCP (`apps/editor/core/SplatOps.cpp`): `splat_list`, `splat_info`, `splat_convert` (to `.aspl`), `splat_preview`
(CPU picture from an orbit, `SplatPreview.h`, base64 PNG or a file) and `splat_place` (new object at x,z or an
existing one by id/index; other components are kept; undo and activity feed as for entity edits). Studio window
**Scans** (Look workspace) shows the same: file list, contents, orbit preview, Convert to .aspl, Place on the map.

Demo: `demos/splat-scene` (a synthetic 40 000-splat garden from `tools/splat/make_demo_scan.py`, converted with
`splatconv --max-sh 0`, 543 KB, with a soldier standing in it). Run:
`AiverseGame --project demos/splat-scene --map 0`.

## Depth from alpha and the proxy surface (G6)

Splats are drawn after opaque and translucent geometry, so meshes already hide the scan and the scan already
covers meshes behind it. What draws after the scan (PRISMA fog, SSAO, DOF, overlays) needs its depth too:
`SplatRenderer::draw` runs a second instanced pass with colour writes off that writes the splat centre depth
where a splat's own alpha reaches the cut (`setDepthAlphaCut`, default 0.5, 0 turns it off). Reference:
`splatAlphaDepthCpu` in `SplatRender.h`.

The proxy surface (`SplatProxy.h`) stands in for the scan where geometry is needed (collision, navigation,
placing objects on the scan): a top-surface height grid in the scan's object space, cells on multiples of
`cellSize`; each splat with opacity >= `minOpacity` raises the cell under its centre to
`centre.y + extentSigma * sigma_y`; cells with fewer than `minSplats` splats are dropped as floaters.
`SplatProxyGrid::heightAt(x, z, y)` queries it; `splatProxyMesh` makes a blocky closed-top mesh. GPU twin
`GpuSplatProxy.h` (catalog `render.splat_proxy`) scatters with integer atomics; use it for multi-million-splat
scans. MCP `splat_proxy {"path", "cell", "minOpacity", "minSplats", "out": "x.obj"}` bakes it and writes OBJ
(the demo garden at 0.25 m: 32x32 cells, 842 filled, tree crown 3.36 m, 5 110 triangles).

A light probe from the scan (`SplatLight.h`): the irradiance a point inside the scan receives from the scan's
colours, as L1 spherical harmonics in the layout of baked light probes (`bake::LightProbeGrid`, 12 floats). Each
splat adds its colour (sRGB approximated by gamma 2) over its opacity-weighted solid angle; overlapping weights
beyond the full sphere are normalised; occlusion between splats is ignored. GPU twin `GpuSplatLight.h`
(`render.splat_light`, 4096 strided lanes summed on the host in the same order). MCP `splat_light {"path", "at"}`.

Still open in G6: shadows of meshes on the scan, and wiring the results in: the proxy into physics/navigation
(today data and an OBJ the game can load as a collision model), the probe into the renderer's ambient.

## Tests

`splat_import` (label `SPLAT`): writes PLY (three encodings, SH degrees 0/1/3), `.splat`, SPZ
v2/v3 (gzip, stored blocks) and v4 (zstd raw blocks) with the reference encodings, decodes them
and compares within the quantisation of each format; checks truncated/hostile files, invalid
splat removal, SH truncation, and that axis conversion maps covariance to `M Σ M` and SH colour
seen along `d` to colour seen along `M d`.

`splat_project` checks the CPU reference against closed-form cases (isotropic splat radius and
conic, pinhole centre, back-to-front order, culling, anisotropy). `splat_gpu_vulkan`,
`splat_gpu_gles` and `splat_gpu_metal` run the GPU twin against it on 1, 257 and 70 001 splats from two
views (inside and outside the cloud, rotated and scaled entity); they also check the gather
bit for bit and render a 32 000-splat scan (sphere shell over a ground disc, SH degree 1) at 480x320
with the GPU path, the CPU path and with a depth plane in front, against `rasterizeSplatsCpu`
(lavapipe and llvmpipe: PSNR 46.7 dB, max byte difference 11, no pixel off by more than 32).
`splat_gpu_vulkan` also renders the scan through `Renderer3D` with an unlit box in front, in the
LDR and the HDR (PRISMA) pass, and checks that the box occludes the scan and the scan keeps its
colours around it. `AIVERSE_SPLAT_CAPTURE=<dir>` writes the frames as PNG.
G4 adds: projection parity in four views (inside, outside, sideways with chunks behind the camera,
far away with LOD) for the plain layout, the chunked layout with culling only and with LOD; LOD image
quality near and far against all splats; the scan rendered from an `.aspl` round trip (46.7 dB against
the original). `splat_import` round-trips `.aspl` (zstd and stored), checks quantisation bounds,
chunk spheres and refusal of truncated/foreign files; `splat_project` checks chunk order invariants and
conservative culling on the CPU.

G6 adds to `splat_gpu_vulkan` / `splat_gpu_gles`: depth from alpha (a blue quad behind the scan shows exactly
where splats wrote depth, against `splatAlphaDepthCpu`; with the cut off the quad covers every pixel) and proxy
parity on the 32 000-splat scan and a random 200 000-splat cloud (identical cells and tops on lavapipe and
llvmpipe), light probe parity at three points (identical); `splat_scene` checks proxy heights and the light probe
(one splat, a closed shell giving pi g) in closed form, floaters, opacity cut and the mesh; `splat_ops`
bakes the demo's proxy to OBJ.

G5 adds `splat_scene` (component archive round trip and schema, map document read/write and ten refusals,
scan -> entity transform, CPU preview colours) and `splat_ops` (MCP end to end on the demo: list skips mesh `.ply`,
info, convert, preview as base64 and file, place new and on an existing object keeping its other components, the
saved map, refusals).

```sh
ninja -C "$BUILD_ROOT" aiverse_splat_import_tests aiverse_splat_project_tests aiverse_splat_gpu_vulkan
"$BUILD_ROOT/aiverse_splat_import_tests" && "$BUILD_ROOT/aiverse_splat_project_tests" && "$BUILD_ROOT/aiverse_splat_gpu_vulkan"
```
