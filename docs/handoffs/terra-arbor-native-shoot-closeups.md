# Native shoot closeups

Implementation faad82652, 9798dbeb8 and 0322b842b. Integrated capture source 92f3d1bb3 includes the current Acer blade bevel. Both Larix and Acer were exported from that exact tree and passed the normal scene verifier (1,606,638 and 1,644,378 LOD0 triangles respectively, 39,413 blades and 980 welded ground section ends in each scene).

![Larix and Acer axes, forks and terminals](../evidence/macro-sand-grass-20261202/larch-maple-side-fork-terminal.jpg)

The review uses the emitted trunk/shoot/leaf geometry from the full glTF. The first column isolates real woody axes, the second keeps the same material at the fork, and the third restores the foliage. Each species has six native Metal captures (wood and attached leaves at each of three fixed cameras). The review excludes crown atlas cards. All captures use the same light and fixed exposure, 960×540 with 8 warmup and 30 sampled frames. Full inputs and captures live under `$BUILD_VOLUME/AIVERSE-builds/pr276-native-shoots-combined/{maple,larch}`.

| Preset | Parent and lateral | Native foliage on lateral | Terminal detail |
|---|---|---:|---|
| Larix | 89 → 91 | 38 needles | Corky short shoot with a swollen terminal and retained scales |
| Acer | 398 → 400 | 8 leaves | Terminal bud with overlapping scale outlines, selected from 64 detailed terminals |

[Measured ring diameters in metres](../evidence/macro-sand-grass-20261202/shoot-geometry-evidence.json). The comparative botanical references are [Larix decidua](https://landscapeplants.oregonstate.edu/plants/larix-decidua) and [Acer platanoides](https://landscapeplants.oregonstate.edu/plants/acer-platanoides). Acer is a generic Arbor preset. Its diagnostic summer capture shows leaves retained alongside the bud.

![Mature trunk and young shoot, ten presets](../evidence/macro-sand-grass-20261202/bark-age-ten.jpg)

The wood material uses the diameter at the base of each native axis as a maturity proxy. This preserves mature trunk and root surfaces and applies finer metric signed height and tangent-space normals to smaller axes. Species render pairs use the same light. All ten were exported from the botanical fixes on this branch and checked locally; only Acer/Larix were exported again from 92f3d1bb3. The captured forks and bud scale outlines remain simplified.

To reproduce, use the repository's normal package-configured Python and built Metal renderbench. Select camera 0/1/2 for the 200/26/13 mm review.

```sh
python tools/renderbench/macro_sand_grass.py OUT --tree maple
python tools/renderbench/verify_macro_sand_grass.py OUT
python tools/renderbench/terra_shoot_review.py OUT
aiverse_renderbench --scene OUT/shoot-foliated-review.json --profile hdr --camera 2 --warmup 8 --samples 30 --freeze-time 0 --capture terminal.ppm --output terminal.json
```
