# TerraWeave checked receivers on the combined MACRO renderer

The integration stage is `058d8d699cb2741e9b7e3539d1df00f1f4fb980e`. Its parent is `6eff0d2c7`. The TerraWeave source is `70f1325a5`, which includes `21a734a54` and `72e888a51`. PR #274 at `040e09518` is already an ancestor of #276 at `816a49e5b`.

The stage reconciles the TerraWeave clipmap and checked terrain/model receiver pipeline with the current MACRO analytic shader and renderer. The old checked terrain packet supports the original ellipsoid layout. Newer grain layouts, coatings and fine relief must pass through the existing fallback whenever the checked representation cannot encode them. Ordinary model materials retain their current MACRO path. The recording-device visibility fixture advances its frame serial before asserting retirement. Native checked model preflight allows up to 60 seconds for an asynchronous Metal pipeline.

## Verification on Apple M3 Ultra

The focused build used `$BUILD_VOLUME/AIVERSE-builds/pr276-terra-overlay`. The final CTest run passed 4/4 in 43.82 seconds.

| Test | Result |
| --- | --- |
| macro_analytic | Passed, 0.41 s |
| geometry_clipmap_gpu_contract | Passed, 1.92 s |
| rt_deform_visibility_caster | Passed, 1.23 s |
| terraweave_mixed_luma_scene_metal | Passed, 40.15 s on native Metal |

The shader matrix comprised all 80 supported combinations of receiver family, seams, virtual texturing, far detail and pass. All 80 GLSL 330 vertex/fragment pairs linked with glslangValidator. All 80 Metal programs compiled with xcrun metal. Generated sources and AIR files are in the build tree under `shader-matrix/`.

Earlier red runs exposed outdated generated shader names, an obsolete expectation for the bounded relief window, simulated retirement without serial progression and an insufficient warmup timeout. The final run includes those paths.

## Integration gate

The integrator owns the merged-tree Mac quick gate after adding #275 and the other final deltas. The historical feature records still have outstanding release/platform evidence under `check_feature.py --ready`. Shader compilation on macOS supplies no native Vulkan runtime result.

## Vulkan terrain shader portability

Stage `384dddaf5e3a775d46f6131f677b1fa400ac8768` splits the terrain shader at the helper for local relief axes. The former 21,217-byte raw literal exceeded the Microsoft C++ compiler limit of 16,380 bytes. The repository-wide check now reports zero oversized pieces. Two C++ probes emitted the complete GLSL before and after the edit. The files compared byte for byte and both have SHA-256 `e86f58747a90927376498aea72daf81aedb0540f2408d0a09097004a4b764c15`. Inputs and logs are under `$BUILD_VOLUME/AIVERSE-builds/macro-terra-msvc-strings`. The limit check ran on macOS; a native Windows compiler run remains separate.
