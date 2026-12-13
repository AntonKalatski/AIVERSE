# Combined crown bake

Stage `93a370d81a407fd1b5db0ffce5b0922019453f64` rebakes pine, birch, willow and larch with the native TAR3 exporter from `df5ca4932207818ada9a1410630145382512c17e`. Each uncompressed archive matched a second native export byte for byte. The full seasons table matched the persisted table for all ten species.

![Native Metal overviews of the four rebaked crowns](../evidence/macro-sand-grass-20261202/four-rebaked-crowns.jpg)

The four summer scene generations and the stock asset verifier passed, including tree geometry, stem and leaf attachments, grass roots and terrain seams. Full-scene LOD0 triangle counts were 1,464,934 for pine, 1,580,934 for birch, 1,636,398 for willow and 1,586,982 for larch. The four Apple M3 Ultra captures used the first camera in scene-crown-review.json at 1920 × 1080, the HDR profile, frozen time, 60 warmup frames and 30 measured frames. Full inputs, verifier logs, JSON reports and PPM captures reside in `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-architecture/combined-{species}`.

The overview reads the young pine taper and lower whorls. The willow shows hanging fine branches and sparse foliage, with conspicuous bare, straight upper scaffold sections. The current distant canopy and trunk tip are visible limitations of the scene. The native skeleton comparison in the architecture handoff reports branch order separately.
