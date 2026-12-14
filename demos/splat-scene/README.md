# Scene from a scan (Gaussian splats)

A scanned garden (`scans/garden.aspl`, 40 000 splats) placed in a map, with an ordinary soldier model standing in
it. The scan is the placed object's `SplatScene` component:

```json
{"type": "scan", "pos": [10, 7], "facing": 90, "components": {"SplatScene": {
  "path": "scans/garden.aspl", "offset": [0, 0, 0], "rotation": [0, 0, 0], "scale": 1.0, "lodBias": 1.0}}}
```

Any `.ply` (3DGS), `.splat`, `.spz` or `.aspl` works as `path`; `.aspl` (made with `splatconv` or MCP
`splat_convert`) loads fastest and carries the chunk table for culling and LOD. See [docs/splats.md](../../docs/splats.md).

The garden is synthetic, so it has no capture licence: `tools/splat/make_demo_scan.py garden.ply` builds it and
`splatconv garden.ply scans/garden.aspl --max-sh 0` converts it.

Run: `AiverseGame --project demos/splat-scene --map 0`.
