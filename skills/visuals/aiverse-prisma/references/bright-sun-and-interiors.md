# Bright HDR sun, dark interiors: PRISMA starting values

For scenes where a strong HDR sun meets dark rooms (a derelict building at golden hour, a warehouse
with sunlit windows). Values are starting points from the external WebGL2 demos (#485, #486), not
calibrated presets; tune per scene and compare stills from the same pose (`?start=...&capture`, see
`docs/renderbench-walk-web.md`). `aiverse_scene_check` warns about the first two problems below.

## lensFlare

The threshold is HDR radiance. With the default threshold 1, a daylight sun makes every lit surface a
flare source and the frame fills with coloured ghost rings.

```json
{"type": "lensFlare", "threshold": 25, "intensity": 0.05, "ghosts": 4, "halo": 0.2, "dirt": 0.3}
```

Raise `threshold` until only the sun disc and lamps produce ghosts, then raise `intensity`.

## lensDistortion

Barrel distortion (`distortion` > 0) pulls the image inwards and leaves black corners at `scale` 1.
`"autoScale": true` zooms just enough to fill the corners (scale ≈ 1.15 at distortion 0.2, 1.30 at 0.5,
1.47 at 1); an explicit `scale` above that is kept. Pincushion (`distortion` < 0) needs no zoom.
`panini` is not included in the fit.

```json
{"type": "lensDistortion", "distortion": 0.25, "autoScale": true, "chromatic": 0.15}
```

## autoExposure next to sunlit windows

Auto exposure needs HDR and `"autoExposureEnabled": true` in a renderbench recipe (or
`AIVERSE_PRISMA_AUTO_EXPOSURE=1`). Metering the whole frame lets a window blow the room to black, and
full adaptation lifts a dark room back to middle grey. Start from:

```json
{"type": "autoExposure", "keyValue": 0.18, "minEV": -4, "maxEV": 4,
 "histogram": true, "histogramLow": 0.4, "histogramHigh": 0.9,
 "highlightRejection": 0.6, "highlightStartEV": 4,
 "darkAdaptation": 0.35, "darkEV": 1.5, "speedUp": 1.5, "speedDown": 1.0}
```

- Window too bright, room black: lower `histogramHigh` or raise `highlightRejection`.
- Room lifted to daylight grey: raise `darkAdaptation` (0 = full adaptation) or lower `darkEV`.
- Pumping while turning: lower `speedUp`, or meter the centre (`meterRegionEnabled`, `meterRadius`).
- A fixed look for captures: `manualExposure: true` with `manualEV`.

## Bounce light balance

`dynamicGI` sources are separate from the direct sun: set `dynamicGI.sunIntensity` / `skyIntensity` to the
direct values and scale bounce with `dynamicGI.indirectIntensity` instead of doubling the GI sun.

## Geometry seams and light leaks

Hand-built procedural rooms leak light and sparkle at seams:

- T-junctions (a vertex of one face lying on the edge of another) leave sub-pixel cracks that show the
  sky or the sun through walls. Split the long edge at that vertex or build walls from one mesh.
- Weld coincident vertices (renderbench welds collision geometry at 1 mm; render meshes are not welded).
- Let walls overlap the floor and ceiling slightly instead of meeting edge to edge; avoid coplanar faces
  (z-fighting).
- Give walls thickness: single-sided walls let shadow maps and GI rays pass through from behind.
