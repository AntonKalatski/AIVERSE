# MACRO sand and grass at submillimetre camera heights

Base `b34f8be48`. From the edge of the sand trail, a camera at 0.45 mm above the bed, near clip 0.09 mm, loses the resolved grains over the lower half of a 1920 × 1080 Metal capture. A diagnostic shader identified rejection by the fragment UV/world metric check. The grass blade pivots sit 0.1–0.3 mm above the soil. Check the same pose and camera descent after correcting the source mesh data.

## Correction and native verification

Tested source `49abb278ab814e3309ceb182ae1ca8fd24fddd4a` on Apple M3 Ultra, native Metal. The trail's physical UV scale is 1/32 metre. On its planar inspection area UV-to-metre conversion is an exact binary scaling of the float32 XZ position used for the geometry. This keeps the two sets of interpolated screen derivatives consistent without relaxing MACRO's metric admission check. Grain cell, diameters, height and physical density retain their authored values.

In `tools/renderbench/macro_sand_grass.py`, blade roots start 0.8 mm below the local terrain. The basal sheath narrows before it crosses the soil. Preserving the 200 × 200 texture proxy layout keeps the original meadow distribution. Regenerated and checked 1,190,980 triangles, 39,413 blades, 3,043 overhangs and 15 maps with:

```sh
python tools/renderbench/macro_sand_grass.py "$scene"
python tools/renderbench/verify_macro_sand_grass.py "$scene"
```

The verifier checks every generated trail vertex for a reversible float32 metric chart and every blade pivot for root burial. The checked-in data describes the generated planar trail; this does not certify the fragment derivatives of other imported assets or prove arbitrary transformed charts.

Built `aiverse_renderbench` in an isolated Release tree on BUILD_VOLUME. Rendered identical cameras at 3.0, 1.0 and 0.45 mm eye height, 0.09 mm near clip, frozen time, HDR and the launcher's lighting and temporal settings. For each pose and each version, ran `aiverse_renderbench --scene "$recipe" --profile hdr --camera "$index" --warmup 35 --samples 30 --freeze-time 0 --capture "$stem.ppm" --output "$stem.json"`. All six completed with an empty error field. In the 1.0 and 0.45 mm views the previous foreground became a smooth texture. After the change distinct faceted grains extend to the bottom of both frames, and the blade at the edge emerges from the bed. The shader probe used to identify the metric rejection was removed before building the final captures.

See the [comparison](../evidence/macro-sand-grass-20261202/grazing-descent.jpg) and [poses and PPM hashes](../evidence/macro-sand-grass-20261202/grazing-descent.json). Full-size PPMs and reports remain under `$BUILD_VOLUME/AIVERSE-builds/pr276-grazing-20261202`. Next integration step is to repeat these three poses with the current renderer integration and the other demo changes in PR #276. Broader renderer, Vulkan and merged-tree gates remain outstanding.
