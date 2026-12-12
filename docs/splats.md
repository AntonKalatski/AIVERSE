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
| G3 | Splat render pass in `Renderer3D::drawCustom`, WebGL2 CPU-sort path | planned |
| G4 | `.aspl` chunked/quantised format, culling, LOD, streaming | planned |
| G5 | `SplatScene` component, persistence, Studio placement and inspector, MCP, skill | planned |
| G6 | Depth from alpha, mesh shadows on scans, light probe from a scan, proxy mesh | planned |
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
| sort (G2) | `std::stable_sort` of (key, index) in `projectAndSortSplatsCpu` | `engine/spatial/GpuRadixSort.h` (`spatial.radix_sort`) | BitExact on equal keys |
| `splat.cull` (G4) | `SplatCull.h` | `GpuSplatCull.h` | Conservative |
| `splat.lod_build` (G4) | `SplatLodBuild.h` | `GpuSplatLodBuild.h` | Tolerance (PSNR) |
| `splat.proxy` (G6) | `SplatProxy.h` | `GpuSplatProxy.h` | Tolerance |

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

## Tests

`splat_import` (label `SPLAT`): writes PLY (three encodings, SH degrees 0/1/3), `.splat`, SPZ
v2/v3 (gzip, stored blocks) and v4 (zstd raw blocks) with the reference encodings, decodes them
and compares within the quantisation of each format; checks truncated/hostile files, invalid
splat removal, SH truncation, and that axis conversion maps covariance to `M Σ M` and SH colour
seen along `d` to colour seen along `M d`.

`splat_project` checks the CPU reference against closed-form cases (isotropic splat radius and
conic, pinhole centre, back-to-front order, culling, anisotropy). `splat_gpu_vulkan`,
`splat_gpu_gles` and `splat_gpu_metal` run the GPU twin against it on 1, 257 and 70 001 splats from two
views (inside and outside the cloud, rotated and scaled entity).

```sh
ninja -C "$BUILD_ROOT" aiverse_splat_import_tests aiverse_splat_project_tests aiverse_splat_gpu_vulkan
"$BUILD_ROOT/aiverse_splat_import_tests" && "$BUILD_ROOT/aiverse_splat_project_tests" && "$BUILD_ROOT/aiverse_splat_gpu_vulkan"
```
