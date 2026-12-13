# iPhone bark specimen delivery

Base a48157fdc. Use authored local mesh chains, shared Renderer3D distance selection, independent shadow LOD and MACRO material tiers. Compare original and optimized scene on the same camera track with several specimens. Physical iPhone 15 Pro paired. Measurements pending.

Implementation stage b69321fa1c53b65e3793efc2cd9e04c69251a2cb. Renderer3DModels.cpp applies a shared rigid LOD0 triangle allowance, a section bounds distance band, native dither transitions and independent shadow cuts. The specimen cook and iOS host live under tools/renderbench. The early density-thinning variant measured 8.77/12.44 ms GPU median/P95 on a physical iPhone 15 Pro over 120 flight samples, but visibly lost moss coverage in both paired cameras. Superseded that variant with closed shoot axes and reduced folded blades at all original insertions. Final acceptance must use a fresh matched pair, captures and a passing verifier on the landed combination. The early timings do not certify the revised implementation.

Stage 25fd1dc31bdd3f850d32361cc2461521e2f9ef54 includes the published sample updates at 18fa566df. The LOD0 check compared all triangle attributes and winding for both plants and verified strictly decreasing triangle counts per section. The revised 2048-square gallery maps exceeded the granular height resource limit. Stage 71cf51453 binds matched, filtered 512-square normal and height maps to the two MACRO-enabled comparison variants. The untouched original remains a third tour control. Re-run the tier, geometry and route assertions on both devices.

## PR 276 device delivery

Implementation b69321fa1. The published botanical gallery and Vulkan portability changes are included through 18fa566df. The conifer integration at a8ae4b9a1 is also present. The tested tree is b409e0f3e163d58e010311798b5947cc5bdd831f. Both release binaries reported this revision.

Each specimen has twelve axial sections. The shared Renderer3D selects the ordinary mesh chain from the projected bounds. The optional 55 mm radius limits LOD0 by world-space distance to the closest part of a transformed section box. It uses the existing 15% screen-size dither band. Visible base meshes, including the outgoing side of a fade, draw against one 90,000-triangle allowance per view. A denied section falls back to LOD1. The independent sun-shadow pass uses at most LOD1. This allowance covers the finest tier of participating rigid draws. Lower tiers, shadow geometry and postprocessing have separate costs. Simultaneous competing draws consume the allowance in stable submission order. A budget denial can cut directly to LOD1.

All 1,949 moss axes and all 23,388 blade insertions survive the mobile cook. Each blade has twelve triangles in full detail, four in the folded intermediate surface and two at distance. The honeysuckle uses the shared meshoptimizer chain. The mobile residual bark material feeds the projected MACRO selector a matched 512-square normal and height pair. The original signed relief remains baked into the support. Near sections allow MACRO 3, later mesh levels cap it at 2 or 1, and subpixel detail retreats to base. The current native receiver guards still decide the physical shader permutation.

## Matched performance and controls

Two visible branches share one camera route. The route approaches a cushion, passes 5 mm from one end of the support while looking along it, visits the twiner, and returns to the starting pose. Each variant used identical sun, resolution, HDR profile, 30 warmup frames and 120 samples. The full-detail control uses the same residual MACRO profile as the optimized asset, with its LOD chain disabled. The original published PBR geometry without that profile was timed as a separate third control. Each device also ran four fixed poses for paired frame captures.

Physical iPhone 15 Pro, A17 Pro, iOS 27.2.1, 960 × 540 internal scene target and 2556 × 1179 landscape drawable. The Mac used Apple M3 Ultra, native Metal and a 960 × 540 drawable. CPU is renderbench CPU frame work. GPU is the Metal command-buffer duration. Device submission interval includes display scheduling and queue delays. It is measured between consecutive sampled submissions, with 119 intervals per 120-frame tour. The runs do not establish long-session thermal behavior, present-to-photon timing or performance at native internal resolution.

| Device and tour | CPU median / P95 ms | GPU median / P95 ms | Submission interval median / P95 ms | Camera triangles, median | Sun-shadow triangles, median |
|---|---:|---:|---:|---:|---:|
| iPhone original | 0.85 / 0.99 | 10.51 / 24.61 | 16.67 / 16.79 | 508,596.0 | 508,596 |
| iPhone before | 0.57 / 1.02 | 13.44 / 35.63 | 16.68 / 28.60 | 508,596.0 | 508,596 |
| iPhone after | 0.97 / 1.78 | 8.54 / 16.31 | 16.67 / 16.92 | 195,398.5 | 105,710 |
| Mac original | 0.36 / 0.41 | 3.52 / 6.76 | — | 508,596.0 | 508,596 |
| Mac before | 0.42 / 0.52 | 4.58 / 8.15 | — | 508,596.0 | 508,596 |
| Mac after | 0.55 / 0.79 | 2.77 / 6.12 | — | 195,398.5 | 105,710 |

The final iPhone route met the 16.7 ms GPU P95 target. Submission interval P95 exceeded 16.7 ms. Per-section draws increased CPU frame work. The fixed iPhone honeysuckle view moved from 13.80 to 13.87 ms GPU P95. The fixed Mac branch-end view regressed from 7.12 to 15.70 ms GPU P95 despite fewer triangles. The wider route improved on both devices. On the tip pose only three of 22 visible sections selected LOD0. The return pose matched the starting LOD counts, MACRO permutation counts and camera triangles. The full per-pose distributions and original sample arrays are adjacent to the contact sheets. See [measurements](../evidence/arbor-bark-mobile/summary.json), [iPhone frames](../evidence/arbor-bark-mobile/iphone-comparison.jpg) and [Mac frames](../evidence/arbor-bark-mobile/metal-comparison.jpg).

## Reproduction on BUILD_VOLUME

The accepted original source model and gallery maps are under `$BUILD_VOLUME/AIVERSE-builds/pr276-publish-bark-specimens`. From the worktree run:

```sh
B=$BUILD_VOLUME/AIVERSE-builds
PY=$B/macro-python/bin/python
SRC=$B/pr276-publish-bark-specimens
"$PY" tools/renderbench/bark_mobile.py "$SRC/specimens" "$SRC/gallery/textures/terra_apple_bark_height.png" "$B/material-showcase/renderbench-release/aiverse_lod_simplify" "$B/bark-mobile-scene"
python3 tools/renderbench/measure_bark_mobile.py "$B/bark-mobile-scene" "$B/bark-mobile-metal-pr276" --bench "$B/bark-mobile-mac/aiverse_renderbench"
python3 tools/renderbench/measure_bark_mobile.py "$B/bark-mobile-scene" "$B/bark-mobile-iphone-pr276" --device "$DEVICE_ID"
"$PY" tools/renderbench/verify_bark_mobile.py --scene "$B/bark-mobile-scene" "$B/bark-mobile-iphone-pr276" "$B/bark-mobile-metal-pr276"
```

For iOS, configure tools/renderbench/ios for CMAKE_SYSTEM_NAME=iOS, arm64, iphoneos, deployment target 17.0, Release. Build AiverseDeviceBench, sign with a development profile covering the phone and install it. Copy the three scene recipes, route, referenced glTF assets, batching sidecars, textures and binary buffers to Documents/bark in the app container. The host writes reports and direct drawable captures to Documents. The local raw PPMs are preserved in the two measurement directories above. The evidence check verifies full triangle winding and every LOD0 vertex attribute after repartition, monotonic authored chains, measured geometry reductions in both passes, tier admission, budget denials, round-trip stability and valid GPU timestamps.

The integration branch has the paired device checks. Main still requires its merged-tree Mac quick gate and the publishing evidence in the feature manifest.

## Five-millimetre bark review
Compare the production tip pose and timed two-specimen route with a hero bark plate material on Mac Metal.

Implementation 98d2f6f4a. Verified merged tree a41cc5d7a80dc86dca43ecd7d2ff2476c5321b8c includes the concurrent seed cone work. The baseline uses the optimized mobile cook from 947285cb6. Keep its output before cooking the new version into a second directory.

The hero bark cooks a periodic elongated plate field, fissures, curled edges and short longitudinal splits into a registered 4096² pigment map and matched 512² height and normal pair. The existing MACRO 3 granular owner traces faceted raised inclusions up to 55 µm within the 250 µm relief bound. Plate pigment and substrate normals also contribute to the visible result. Full section geometry, coarser materials, camera and shadow triangle counts matched the control. The hero pigment adds a 34 MiB PNG on disk plus two 512² maps. Device memory impact and iPhone performance of these new maps are unmeasured.

[Paired native crops](../evidence/arbor-bark-plates/comparison.png), [full before](../evidence/arbor-bark-plates/before.png), [full after](../evidence/arbor-bark-plates/after.png), [same maps with MACRO capped at 2](../evidence/arbor-bark-plates/cap2.png), [summary](../evidence/arbor-bark-plates/summary.json), [per-frame samples](../evidence/arbor-bark-plates/frames.json.gz).

M3 Ultra Metal, 960 × 540, HDR. The 5 mm tip uses camera 2 with automatic focus enabled (18 px reference radius). The cap control moves three draws from tier 3 to tier 2. Three 120-frame tours per version following 30 warmup frames per run, paired in AB/BA/AB order. CPU median/P95 0.61/1.29 → 0.59/0.77 ms, GPU 4.27/12.40 → 4.26/12.06 ms, submission interval 10.02/19.65 → 10.01/12.76 ms. All three new runs passed the interval P95 target individually (12.17, 12.10, 14.61 ms). Eight of 357 new intervals exceeded 16.7 ms, maximum 30.54 ms. The third baseline run contained a 10.03 s stall, included in all statistics. Run-to-run variability limits speedup attribution. Intervals measure callback start to start and include display scheduling. Camera and sun-shadow median triangles were 195398.5 and 105710 for both materials. These measurements cover the desktop route only.

To repeat, use the baseline and new cook directories as the first two arguments. Build aiverse_renderbench from the tested tree and run the command in [the recorded verification](../evidence/arbor-bark-plates-metal.json). The script checks source geometry and winding, identical routes and per-frame triangle counts, valid GPU timings and the MACRO 2 control. The integrator retains the main merged-tree quick gate and web publication.

## Shared renderer integration

Tested 43751dda11117cb8c2866680aea36d64a64b9544 after integrating the MACRO graph renderer at 6aa9f0f35. Reconfigured and rebuilt Release renderbench on BUILD_VOLUME. A separate fresh cook reproduced the three hero images, both mobile glTFs, scene and route byte-for-byte. The comparison images, sample archive and summary linked above now show this integrated revision. The earlier stage timings remain above for provenance.

| Integrated route | CPU median / P95 ms | GPU median / P95 ms | Callback interval median / P95 ms | Over 16.7 ms | Worst interval ms |
|---|---:|---:|---:|---:|---:|
| before | 0.57 / 1.61 | 4.68 / 14.61 | 9.98 / 14.55 | 12 / 357 | 41.79 |
| after | 0.59 / 1.80 | 4.44 / 12.70 | 9.98 / 15.24 | 15 / 357 | 29.83 |

Individual new route interval P95s in order (ms): 15.34, 11.95, 19.00. See [integrated verification](../evidence/arbor-bark-plates-integrated-metal.json).

## Tip detail sampling correction
Compare a denser close material chart against 7987db62f at the same tip and along the full route.

Published 7987db62f is the before material. Tested cook e45bea5c5593035dbae0618bc09e665247b6a7ef on the same Mac Metal Release binary (renderer 43751dda1). A PRISMA-focus-off capture of the previous material preserved the soft near bark. Changing only its chart frequency in a diagnostic produced resolved boundaries. Final hero colour, normals and height share a 40 × 60 mm repeat; 4096² pigment gives 9.8 × 14.6 µm per texture sample. Worn openings and irregular raised plate shoulders use the same material coordinates. Coarser materials keep their original chart. The existing per-section distance and triangle budgets apply. A size-matched crop is in [the comparison](../evidence/arbor-bark-density/comparison.png); the [focus-off diagnostic](../evidence/arbor-bark-density/previous-focus-off.png) is a full frame. Raw [route samples](../evidence/arbor-bark-density/frames.json.gz) accompany the [verification](../evidence/arbor-bark-density-metal.json).

Three paired 120-frame tours per version on M3 Ultra, HDR 960 × 540. Camera and sun-shadow triangle counts matched frame by frame. In the first new tour the overview and return have zero tier-3 draws; the tip has three. These counters measure submitted work. Resident image memory and whole-frame GPU time are distinct.

Before median / P95 (ms): cpuFrameMs 0.58 / 0.79, gpuMs 5.46 / 14.56, submissionIntervalMs 10.00 / 17.81. Intervals above 16.7 ms: 19/357.

After median / P95 (ms): cpuFrameMs 0.57 / 0.73, gpuMs 4.55 / 10.85, submissionIntervalMs 9.98 / 12.25. Intervals above 16.7 ms: 6/357.

Reproduce with the two successive scene cooks and the command in the verification report. The current material was tested on Mac only.

## CPU scaling on repeated specimens
Measure the production two-object tour and 16/64-object layouts with shared geometry, identical sun shadows and matched camera samples.

Implementation and verification tree 91a945ed0f6ac78f95530b004db76b4a991047be, based on c1be1427e. The direct control used the saved pre-change Release executable. The updated executable compiled the changed translation units in the same BUILD_VOLUME Release build. Its CMake git-describe label predates the source changes. The photographed material, camera route, near budget, sun settings and 960 × 540 drawable are shared. The eager scene loads one moss and one vine asset, then adds translated instances of the vine in a grid at 19 × 22 cm spacing around the original. This measures a repeated-asset render workload. It does not cover AI, scene loading, independent material sets, per-object simulation or streaming.

The cooked recipe now allows conventional instancing and CPU-authored MDI. GPU-authored ICB stays outside this MACRO parity setup. The model owner reuses the node transform, primitive base within a mesh and per-draw fade eligibility. Metal snapshots the existing indirect-uniform opt-in once at the beginning of each frame. Control and updated paths matched camera trajectory, camera and sun-shadow triangle counts, per-tier node counts and the hero triangle budget on every frame. At 5 mm the two-object frame was pixel-identical. On the 64-object overview and tip the mean RGB-channel error stayed below 0.002 on a 0–255 scale for both updated modes. Batching uses a conservative union of projected material tiers; some distant tier-0 members can share tier 1.

M3 Ultra Metal, 30 warmup and 120 sampled frames, three rotated-order repeats per case. Whole-frame CPU work (median / P95 ms), including queue stalls inside the render callback:

| Objects | Baseline direct | Updated instancing | Updated instancing + CPU MDI eligible |
|---:|---:|---:|---:|
| 2 | 0.61 / 0.84 | 0.54 / 0.81 | 0.59 / 1.03 |
| 16 | 1.39 / 1.93 | 1.16 / 1.81 | 1.23 / 1.94 |
| 64 | 3.92 / 5.21 | 2.53 / 2.95 | 2.69 / 3.13 |

On 64 objects median API draw calls fell from 2398.5 to 213. Updated instancing GPU P95 was 18.30 ms and submission-interval P95 was 19.96 ms, above 16.7 ms. The two- and sixteen-object interval P95s were 12.16 and 16.94 ms. All sample distributions retain outliers, including multi-second stalls in some direct/MDI runs. These are elapsed CPU-side frame measurements; they do not measure processor utilisation. No new physical iPhone timing accompanies this stage.

The default Metal backend opts into CPU MDI via `AIVERSE_METAL_CPU_MDI=1`. Its standard 16-command threshold submitted 614 indirect commands across the three two-object tours, and zero at 16/64, where a batch is dominated by repeated instances. A separate two-repeat run with `AIVERSE_METAL_MDI_MIN_COMMANDS=4` really submitted 3155 indirect commands in 512 batches over 240 frames at 64 objects. Median draws fell to 201, CPU P95 rose to 3.64 ms. Keep the existing backend opt-in and threshold. The 64-object stress fixture does not establish a general break-even point for MDI.

Reproduce the main matrix using [the recorded command](../evidence/arbor-bark-cpu-scale-metal.json) or supply an equivalent baseline executable built from c1be1427e. For the threshold experiment run the written cpu-N-mdi-0.json recipe with the same tour, samples, warmup and both environment variables above. [Full distributions](../evidence/arbor-bark-cpu/frames.json.gz), [summary including GPU and pacing](../evidence/arbor-bark-cpu/summary.json), [small MDI groups](../evidence/arbor-bark-cpu/threshold4.json), [pixel checks](../evidence/arbor-bark-cpu/captures.json) and [64-object overview](../evidence/arbor-bark-cpu/64-camera-0.png). The standalone ModelLodTransition test exited 0. The native STRATA depth multiview test passed exact RGBA and sun-shadow depth comparisons in two views on the updated backend. Main release and its merged-tree quick gate remain with integration.
