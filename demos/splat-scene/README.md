# Scene from a scan (Gaussian splats)

A synthetic garden (`scans/garden.aspl`, 40 000 splats) placed in a map, with an ordinary soldier model standing in
it. The scan is the placed object's `SplatScene` component:

```json
{"type": "scan", "pos": [10, 7], "facing": 90, "components": {"SplatScene": {
  "path": "scans/garden.aspl", "offset": [0, 0, 0], "rotation": [0, 0, 0], "scale": 1.0, "lodBias": 1.0}}}
```

Use `.ply` (3DGS), `.splat`, `.spz`, static `.gltf` / `.glb` with `KHR_gaussian_splatting` or `.aspl` for `path`. `.aspl` (made with `splatconv` or MCP
`splat_convert`) loads fastest and carries the chunk table for culling and LOD. See [docs/splats.md](../../docs/splats.md).

The garden is synthetic, so it has no capture licence: `tools/splat/make_demo_scan.py garden.ply` builds it and
`splatconv garden.ply scans/garden.aspl --max-sh 0` converts it.

Run: `AiverseGame --project demos/splat-scene --map 0`.

To time the 40,000-splat scan by itself, follow the
[offscreen Metal instructions](../../docs/splats.md#timing-the-garden-on-metal).
The game command above also draws the placed character and map.

In Studio select the scan in the Hierarchy and open **Inspector → Gaussian scan**.
Set **Offset Y (m)** to 0.25, undo, redo, save and reopen the project.
The garden moves up by a quarter metre. The soldier and scan file stay intact.

For a collision and navigation mesh aligned with the garden, select the
scan object under **Bake coordinates** in **Scans** before baking. The
1×1 footprint snaps the authored (10, 7) to (10.5, 7.5). The exported
vertices already include the east-facing rotation. See the
[placement guide](../../docs/splats.md#align-an-exported-proxy-with-a-map-object-g6e).
