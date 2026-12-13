# Close thin-sheet shadow coverage

Baseline `1a113f595`. Reproduce the large staircase on multiple blades at two very close ranges, isolate the directional-light and lens contributions, and check ground-cast shadows after adjusting the receiver path and local shadow precision.

## Stage 8c23c2df259db9d1b1dc15eb1861d1b0282aca96

The native Metal reproductions approach the backlit blade to 12.36 mm and 12.93 mm on different axes. The supplied screenshot is a crop without a recorded free-flight pose. In both repros, disabling only directional-shadow sampling removed the interior steps. Disabling PRISMA focus instead changed the distant silhouettes and retained the steps. Removing only the leaf MACRO profile reproduced the fault on ordinary WindRig thin sheets. A diagnostic reduction of the projected texel from 0.161 to 0.046 mm on the first view retained the jumps and reduced map coverage; the shipped recipe retains its original projection. A constant visibility diagnostic isolated the staircase to the shadow lookup.

The nearest depth in the PCSS blocker search changed abruptly as one shadow texel entered a search tap, even though final visibility already used bilinear PCF. For magnified thin sheets the search now interpolates blocker weight and weighted depth gap separately over the four stored sample centres. Each comparison projects the receiver plane to its actual stored centre. The same receiver-plane path now handles ordinary WindRig and analytical relief leaves. Other materials keep their existing search budget. Two unchanged shader literals in MacroAnalyticShaders.h were split at a function boundary to satisfy MSVC's source-literal length limit.

Full-resolution [before/after crops](../evidence/macro-sand-grass-20261202/close-grass-shadow.png) accompany the [capture hashes and measurements](../evidence/macro-sand-grass-20261202/close-grass-shadow.json). Each row in the figure shows the original, corrected image, and the respective darkening against an unshadowed image multiplied by three. The two camera poses, base/material controls and ROI checks ship in the `shadows` launcher mode.

| Material | Native view | 99.9th percentile attenuation curvature, before → after | 90th percentile core darkening, before → after |
|---|---|---:|---:|
| Relief + WindRig | Backlit | 15 → 6 | 37 → 37 |
| Relief + WindRig | Oblique | 12 → 3 | 37 → 38 |
| Ordinary + WindRig | Backlit | 26 → 7 | 54 → 37 |
| Ordinary + WindRig | Oblique | 13 → 3 | 54 → 38 |

At native 1920 × 1080 with frozen time and fixed exposure, all twelve final framesets passed their respective tests. Ground-shadow ROI fractions were 50.02% near and 49.65% midrange. Peak grass-cast ground darkening was 118.53 and 120.74 in eight-bit luma. Backlit whole-frame GPU medians were 44.13 → 44.99 ms for relief and 42.63 → 42.97 ms for the ordinary sheet. These are shared-machine timings. The additional low-across-the-roots control preserved the broad ground and stem shadows. `macro_analytic` and `macro_appearance_shaders` passed. GLES3 raw and hardware-compare lit shader sources compiled under glslangValidator. The full repo MSVC string-limit checker passed. No Vulkan/mobile device run was performed at this stage.

Repeat via `bash demos/macro-sand-grass/run.command shadows`. Local native reports and PPMs are in `$BUILD_VOLUME/AIVERSE-builds/pr276-grazing-20261202/close-shadow-final/shadow-captures`. The branch integrator owns the combined camera/LOD rerun and merged-tree Mac quick gate.
