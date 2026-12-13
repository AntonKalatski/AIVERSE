# MACRO sand review microshadow stability

Tested fix `38b5c9c4153df209e5af46175c4db82ea77066bb`, planning commit `7bbe6b515`, previous review head `b34f8be48`. On this native-resolution demo, moving the projection sample every frame changed point-sampled grain facets and their local shading even with a stationary camera. Setting the authored PRISMA temporalResolve jitterPixels to zero leaves historyWeight at 0.55 and retains native-resolution history, SMAA, the 8192 shadow map and grain microShadowStrength 0.86. Updated the generator, asset verifier and demo README. The previous recipe fails the new verifier, the regenerated recipe passes with 1,190,980 triangles, 39,413 blades and 15 maps.

## Native checks

Apple M3 Ultra, Metal, 1920 × 1080. The comparison uses the generator's camera 2 (18 cm above sand) and camera 3 (8 mm). Each result measures 16 actual captured frames from the same camera pose or matched slow yaw. Applied the environment from run.command including temporal, jitter and auto exposure enabled, 65 warmup frames, 80 measurement frames, --freeze-time 0, --motion-yaw 0 or .00008. Read back 16 frames using --sequence. Compared grayscale in the centre 960 × 540 region. The moving runs include actual camera motion.

| Camera / yaw | Mean absolute difference, before → after (0–255) | Pixels changing by >2, before → after |
|---|---|---|
| 18 cm / fixed | 7.35 → 0.37 | 65.07% → 0.46% |
| 18 cm / moving | 7.35 → 4.55 | 64.75% → 35.32% |
| 8 mm / fixed | 2.02 → 0.34 | 15.59% → 0.16% |
| 8 mm / moving | 2.12 → 1.10 | 16.08% → 5.43% |

The 18 cm fixed baseline retained identical temporal differences when only sun-shadow sampling was disabled. Disabling jitter on the old recipe reproduced the final fixed-recipe measurements at both heights. The fixed camera's mean horizontal luminance gradient increased from 12.05 to 14.78 at 18 cm and from 7.53 to 7.74 at 8 mm. Both fixed reports recorded temporal resolve and MACRO tier 3 grain draws. As a sensitivity check, switching off analytical grain microshadows alone changed the 8 mm fixed image by a mean absolute 6.27 gray levels. These paired tests cover one device and two authored poses. They do not measure other materials, viewing angles, backends or throughput.

[Animated 1:1 crop, previous view on the left and fixed view on the right](../evidence/macro-sand-grass-20261202/grain-stability.webp). [Sequence measurements](../evidence/macro-sand-grass-20261202/grain-stability.json).

## Reproduce

From the checkout, generate the scene and run the asset verifier. Build aiverse_renderbench on BUILD_VOLUME. In the demo launcher environment, invoke the binary as follows with separate directory and report paths for each run.

    aiverse_renderbench --scene scene/scene.json --profile hdr --camera 2 --freeze-time 0 --motion-yaw 0 --warmup 65 --samples 80 --sequence frames --output frames.json

Repeat with --camera 3 and --motion-yaw .00008. The normal interactive entry point is `bash demos/macro-sand-grass/run.command review`; Page Up / Page Down switch presets. No renderer source or global PRISMA defaults changed for this fix. The feature-wide readiness manifest and full Mac quick gate remain open as recorded in the previous handoff.
