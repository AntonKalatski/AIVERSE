# Arbor gallery bark

Source commits cf58bd515 and 8d90e84b4 on a4a47df6f. Transfer both commits in order. The gallery generator now registers separate pigment, tangent-space normal, signed linear displacement and ORM images for spruce, pine, fir, larch, oak, birch, maple, apple, willow and poplar. Four registered botanical scans supply the measured source patterns. Six additional species are authored derivatives. UV periods are 24 × 36 cm. The chart remains periodic at that scale.

Run the existing gallery generator and its validator with the same output directory:

```sh
python tools/renderbench/macro_sand_grass.py OUT --tree apple
python tools/renderbench/verify_macro_sand_grass.py OUT
```

All ten gallery materials passed glTF URI checks, texture resolution and signed height versus optical normal checks on their bound files. Their measured relief spans 0.408–1.889 mm. On the common station the measured median metres per metre of chart varied from 0.864 to 0.975 around the trunk and from 0.994 to 1.033 up the trunk across species. Increasing the chart dimensions and dividing the old UV coordinates by four preserves those derivatives. The ordinary apple generator produced 1,345,596 LOD0 triangles; its asset/soil root verification passed.

The comparison uses identical ground, geometry and camera for each before/after pair. The ten frozen trees were rendered on Apple Metal at 960×540 with 8 warmup and 30 measured frames for cameras at 36 mm and 432 mm. The probe reused the native gallery buffers and rescaled just the bark UV accessors. See the [trunk comparison](../evidence/macro-sand-grass-20261202/botanical-bark-trunks.jpg), [close comparison](../evidence/macro-sand-grass-20261202/botanical-bark-macro.jpg) and [frame hashes and measured relief](../evidence/macro-sand-grass-20261202/botanical-bark-maps.json). Raw Metal frames and full-resolution species PNGs are under $BUILD_VOLUME/AIVERSE-builds/pr276-botanical-bark. An intermediate experiment applied the pre-existing apple fine relief to all ten species. It introduced block shading on the close birch. 8d90e84b4 retains the original apple detail and uses each other species’ continuous height and normal maps.

Integrate with the parallel foliage and canopy work, taking the new BARK_TILE import as the only geometry edit here. Main squash, merged-tree Mac quick gate and publication remain with the integrator.
