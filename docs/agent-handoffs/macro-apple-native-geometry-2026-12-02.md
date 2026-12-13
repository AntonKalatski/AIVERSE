# TerraWeave apple geometry for the MACRO trail

`cde144b076131f2a9020f705c48db22eb2e31fbe` adds a deterministic offline bake from `findBotanicalPreset("apple")`, `treeProfileAtAge`, `generateTree` and `buildArborMesh`. TerraWeave's native owners on the checked receiver branch `72e888a51` and demo base `19508f239` have identical source. The summer tree uses seed 2718, age 55/100 and native high-detail botanical mesh settings. Existing demos launch with the checked-in 332 KiB gzip, without a compiler or package download.

Regenerate from the repository root with a local C++20 compiler and the renderbench NumPy environment:

```sh
c++ -std=c++20 -O2 -I . tools/renderbench/terra_apple_export.cpp -o /tmp/terra_apple_export
python3 tools/renderbench/terra_apple_geometry.py --bake /tmp/terra_apple_export
```

Two native runs on Apple Silicon produced the same 625,352 bytes, SHA-256 `96c22ba6ada539ee50158d24c1f3e399942e2eadcf93adaba3dc90e8720be7da`. The loader's source matches those bytes after decompression. Returned groups are Y-up metres, with positive normalized vertex normals, finite positions and UVs, and in-range indices. Bark and attached petioles have 20,012 triangles, native atlas sprays have 2,176, and geometric leaves have 26,496. Overall height above ground is 3.26 m. The native root flare extends 0.15 m below ground.

Each of 276 short shoots starts at the centre of an emitted native spray's basal edge, exactly where Arbor sampled its curved owner. Four contiguous petiole-and-blade pairs grow on each shoot. The 1,104 opaque leaves span 92 branch owners, from 0.61 to 2.62 m above ground on multiple sides. Their metric charts are 36 × 72 mm with the petiole at V=0. Other owners carry the native two-by-two atlas sprays. The trunk uses a local metric triangle chart. The hero leaf is on branch 100 around (1.480, 1.291, 1.586) m.

`ade84017e90cc8cf128a0f00f17186a0e4e0a373` selects the unobstructed side of the hero petiole. An independent two-sided ray test against all three output groups found the trunk at 8.00 mm in its camera, the geometric leaf at 5.95 mm in its camera, and the woody petiole at 94.47 mm in its camera. The nearest leaf behind the petiole was 120.51 mm away. Native scene captures and final placements belong to the combined demo build.

## Ground contact and branch chart

`26567e764f0274d08adc8d930ac23e66be508b3a` adapts the lower 29 cm of the small tree's root flare. The longest native buttress extended to a 0.67 m radius at −4 cm and fell to 0.30 m radius at +9.2 cm across a single polygon strip. Tucking its tip down and in removes the conspicuous flat feet at the demo soil plane. The original upper trunk, limb attachment points and leaf meshes remain above the deformation. The camera centres still intersect bark, leaf and petiole at 8.00 mm, 5.95 mm and 94.47 mm.

The bake now develops each woody branch as one shared-vertex chart with one native cylinder seam. Its circumferential edges and actual face lengths constrain U. The branch growth direction constrains V. This replaces independent per-triangle phases. On the trunk's front between 0.33 and 1.05 m, the median absolute vertical component of the V tangent was 0.977. The trunk camera measured 0.983.

[Matched root and ground crops](../evidence/macro-sand-grass-20261202/apple-root-contact.webp) use the ordinary integrated renderer on Apple M3 Ultra, the same material, soil, tree placement, camera, fixed time, direct sun and exposure settings. Both 1920×1080 runs completed with empty renderer errors. Their full frames, glTFs and reports are in `$BUILD_VOLUME/AIVERSE-builds/pr276-grazing-20261202/apple-flare-chart/{before,after}`. Bark colour changes are owned by the material stage and were excluded from this geometry comparison.
