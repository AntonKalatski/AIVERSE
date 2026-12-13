# Moss and honeysuckle on an Arbor apple branch

Stage 2f2651463737f2da902e6642beeb5d393c0f8025, based on integration/pr276-macro-grass-20261202 at 925dcb0b3f2225874e4161c38dbe50adfdf79a8e. Source is tools/renderbench/bark_specimens.py. The exhibit uses rings 4 and 5 of branch 6 from Terra Arbor's committed apple (seed 2718), interpolates the measured cross sections, and bakes the gallery's signed metric apple bark height into the common mesh. Both plant placements sample triangles from that mesh. This is an offline static exhibit with fixed cameras.

The photographs and 7 mm scale in the [British Bryological Society field guide](https://www.britishbryologicalsociety.org.uk/wp-content/uploads/2020/12/Orthotrichum-affine.pdf) show short pointed leaves that radiate from individual upright shoots. The six vegetative cushions use 1,949 separate tapering axes and 23,388 lanceolate leaves, roughly 2–4 mm long. The sample omits sporophytes. The [NC State Extension photographs](https://plants.ces.ncsu.edu/plants/lonicera-periclymenum/) show paired ovate leaves and a slender reddish shoot (especially Kathleen Moore's Serotina stem). The sample has 9 opposite-leaf nodes, 18 petioles continuous with the blade shells and one stem over 2.30 turns. Winding pitch and cushion distribution are authored choices. The twiner reuses the apple blade material and mesh profile as a broadleaf approximation.

Regenerate the apple maps with the existing macro_sand_grass.py OUT --tree apple workflow, or use the verified gallery texture directory. The sample requires NumPy and Pillow. Example from the worktree:

```sh
PY=$BUILD_VOLUME/AIVERSE-builds/macro-python/bin/python
OUT=$BUILD_VOLUME/AIVERSE-builds/pr276-bark-specimens
MAPS=$BUILD_VOLUME/AIVERSE-builds/pr276-botanical-bark/authored-apple/textures
"$PY" tools/renderbench/bark_specimens.py "$OUT" "$MAPS"
BENCH=$BUILD_VOLUME/AIVERSE-builds/pr276-macro-grass-20261202/aiverse_renderbench
for s in moss vine; do
  for k in overview macro; do
    for m in bare "$s"; do
      view="$OUT/$s-$k-$m"
      "$BENCH" --scene "$view.json" --profile hdr --camera 0 --warmup 12 --samples 60 --capture "$view.ppm" --output "$view-results.json"
    done
  done
done
```

[Overview and macro, moss above vine](../evidence/arbor-bark-specimens/comparison.jpg). Full frames and [per-frame measurements](../evidence/arbor-bark-specimens/measurements.json) are adjacent. Machine is Apple M3 Ultra, native Metal, 960 × 540. The renderer reports revision v3.1.0-2223-g06304502a. Median GPU time in ms (bare / specimen) was 0.90 / 3.57 for moss overview, 0.71 / 4.49 for moss macro, 0.93 / 1.58 for vine overview and 0.73 / 1.00 for vine macro. The moss macro P95 was 9.15 ms. These are isolated paired runs. Scene triangles are 92,160 bare, 388,408 moss and 120,188 vine. Hero geometry has no distance LOD. Raw frame, JSON and log files remain in OUT above.

The [recorded test](../evidence/arbor-bark-specimens-mac.json) regenerated all three geometry buffers and glTF documents byte-identically. All 1,949 shoot bases sat 0.12 mm below the sampled bark triangles. For 641 stem rings the innermost vertex lay 0.084–0.295 mm beneath the local bark tangent plane. This is a sampled contact check. Inter-ring and whole-leaf intersection distances were not measured. The first render of the detailed vine exposed an incomplete glTF texture table. The stage above binds all six textures and the final native vine load reported six textures and zero asset warnings.

Integrator handoff: take the stage and its evidence commit together. The original integration worktree was read only. Main integration, merged-tree Mac quick gate and public web evidence remain with the integrator.

## PR 276 integration on 2 December

The accepted commits remain in the integration history. On 7ece654f0 the complete apple gallery was regenerated using the material and shoot changes from 124d33528. Branch 6 has a basal diameter of 107 mm and resolves to the current mature bark stage. The gallery validator checked shoot geometry, leaf attachments and substrate. Eight specimen/control runs completed on native Metal with no asset warnings. The CPU generator and gallery validator were checked again at a41c369ca after the concurrent Vulkan shader portability change. See the [integration test](../evidence/arbor-bark-specimens-pr276-integration.json), [four updated views](../evidence/arbor-bark-specimens/integration/comparison.jpg) and [paired GPU measurements](../evidence/arbor-bark-specimens/integration/measurements.json). With the refreshed bark, moss bases were embedded 0.120 mm and all vine rings overlapped the local tangent plane by 0.103–0.214 mm. The three baked samples reproduced byte for byte. Raw integrated outputs are in $BUILD_VOLUME/AIVERSE-builds/pr276-publish-bark-specimens.
