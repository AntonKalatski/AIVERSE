---
name: aiverse-splats
description: Put a scanned real place (Gaussian splatting scan .ply/.splat/.spz/.aspl/.gltf/.glb) into an AIVERSE game or tool - import, convert to .aspl, preview, place on the map with components.SplatScene, draw with SplatRenderer between beginScene and render, chunk culling and LOD, depth from alpha, proxy surface for collision.
---

# Scenes from scans (Gaussian splats)

Guide and stage state: `docs/splats.md`. Code: `engine/render/splat/` (target `aiverse_splat`). GPU twins:
`render.splat_project` (projection + sort, tolerance) in `engine/compute/ComputeTwinCatalog.h`.

## Which API

| Need | Use |
|---|---|
| A scan in a game map, no code | the placed object's `components.SplatScene` in the map: `{"path": "scans/room.aspl", "offset": [0, 0, 0], "rotation": [yaw, pitch, roll], "scale": 1, "lodBias": 1}` (`SplatSceneDocument.h`); the game client draws it (`apps/client/ClientSplats.cpp`). Only `path` is required |
| Read a scan file | `importSplats(name, bytes, options)` (`SplatImport.h`): .ply (3DGS), .splat, .spz (v2-v4), .aspl, .gltf/.glb (KHR_gaussian_splatting); axes converted to engine RUB, SH capped by `maxShDegree` |
| Stream a local scan | Store uncompressed for streaming in Scans, `splat_convert` with `"compress":false`, or splatconv `--no-compress`. Native loose-file reader `streamSplatAspl` can display the first 65,536 samples during load. Budget the entire final cloud. |
| Ship a scan | convert to `.aspl` (`SplatAspl.h`, CLI `tools/splat/splatconv.cpp`, MCP `splat_convert`): chunked draw order, quantized, zstd; 5-10x smaller than PLY |
| Draw in your own renderer loop | `SplatRenderer` (`SplatRenderer.h`): `init(device)`, `upload(instance, cloud, false, &chunks)`, then `drawSplats(renderer3D, sr, instance, model)` (`SplatRenderer3D.h`) after `beginScene`, before `render` |
| ECS component in code | `SplatScene` (`SplatComponents.h`, schema `aiverse.splat.scene` v1, integers: mm, milli-degrees, permille) + `splatSceneLocal(s)` for the local transform |
| Ground / collision / placement on a scan | proxy surface `buildSplatProxy(cloud, params, grid)` + `grid.heightAt(x, z, y)` and `splatProxyMesh(grid)` (`SplatProxy.h`; GPU twin `GpuSplatProxy.h` for big scans), MCP `splat_proxy` (OBJ or .proxy.json) |
| Ambient light for models inside a scan | `splatLightProbeCpu(cloud, at)` (`SplatLight.h`, L1 SH in the baked-probe layout; twin `GpuSplatLight.h`), MCP `splat_light` |
| Scan hides what is drawn after it (fog, SSAO, overlays) | on by default: `SplatRenderer::setDepthAlphaCut(0.5)`; 0 turns it off |
| A picture of a scan on the CPU (thumbnails, agent look) | `renderSplatPreviewCpu(cloud, view)` (`SplatPreview.h`), MCP `splat_preview` |

## Rules

1. Splats are presentation, not simulation: never read splat data in gameplay logic. Collision and navigation
   come from the baked proxy (`splat_proxy`, `SplatProxy.h`), not from splats.
2. Keep scans relative to the game content; absolute paths and `..` are refused at map load and in MCP.
3. Prefer `.aspl` in shipped games: it loads without a sort and carries the chunk table for culling and LOD.
   `lodBias` 0 draws every splat; higher drops low-importance splats of far chunks first.
4. For glTF, export a static KHR_gaussian_splatting scene (POINTS, ellipse). Bundle external buffers
   under the scan directory or embed them. Check warnings with `splat_info` and convert to .aspl before shipping.
   Ordinary glTF models stay with the model importer. Mesh `.ply` files belong to the model importer (`ModelPly.cpp`); `detectSplatFormat` tells them apart.
5. A new splat algorithm needs a GPU twin (Vulkan/GLES/Metal from one body) checked against the CPU reference by
   a stated tolerance; load-time code is exempt with a `GPU-TWIN: exempt` comment and a catalog row.

## MCP

- `splat_list` - scan files in the open game with formats and sizes.
- `splat_info {"path"}` - format, splats, dropped, SH degree, bounds, chunks, warnings.
- `splat_convert {"path", "out": "scans/x.aspl", "max_sh", "compress"}` - write .aspl.
  For edits choose a new output. Optional `crop:[xMin,yMin,zMin,xMax,yMax,zMax]` filters centres in engine metres. `minOpacity` removes faint samples. `alignGround:true` centres the retained X/Z bounds and moves their lowest centre to Y=0. `scale` then rescales positions and radii uniformly. Reopen the result and bake its proxy.
- `splat_preview {"path", "yaw", "pitch", "distance", "width", "height", "out"?}` - CPU picture (base64 PNG or file).
- For a static map object, read `placements` from `splat_info` and pass its `token` as `placement` to `splat_proxy`
  with a new `.proxy.json` output. The resulting world coordinates match the initial client pose. Never transform
  the mesh a second time. Fetch a fresh token after changing the object.
- `splat_proxy {"path", "cell", "minOpacity", "minSplats", "out": "scans/x_proxy.obj"}` - bake the proxy surface.
  Use a new `scans/x.proxy.json` for one static mesh. Load with `physics::Scene::staticCopy` and `nav::staticMeshSceneTriangles` → `nav::NavMeshBuilder::build`. Use matching scan coordinates, inspect gaps and overhangs, and increase cell size if the vertex limit is reached.
- `splat_light {"path", "at": [x, y, z]}` - L1 SH irradiance the scan gives a point (12 floats, up / down).
  For a single map-wide probe, save the map, use world-aligned scan axes and read `lightbake_get`. Supply `bake.folder` as `bakeFolder` only if no bake exists. Reload the game map. Existing bakes and baked-only lights are protected.
- `splat_place {"path", "type", "x", "z"}` or `{"path", "id"|"index"}` - object with `components.SplatScene`.

## Studio

Window **Scans** (Look workspace): file list, contents, orbit preview, Save new .aspl (crop, clean, align, scale), Bake collision and navigation, Bake ambient for this map, Place on the map.
Select a placed scan in the Hierarchy and use **Inspector → Gaussian scan** to edit offset in metres, yaw/pitch/roll in degrees, scale, LOD bias or visibility. Save the map. After moving a scan, refresh the placement and rebake any world-space proxy.
