# MACRO sand & grass: dense grains, fine leaf relief, metric shadows

Branch: demo/macro-sand-grass-20261201. Previous reviewed commit:
63f713147f80cd069eb8e17e02114a46f61f21e6. User feedback: sparse regular
grain coverage, disappearance on extreme approach, poor leaf texture,
missing near grass shadows and low-quality more distant shadows.

## Implemented source changes

- MacroMaterialBlock.h / MacroMaterial.h: opt-in overlapping granular
  layoutVersion 5; optional explicit normalHeight fineRelief profile.
- MacroAnalytic.h, MacroComposite.h, MacroMicroShadow.h,
  MacroProjectedDetail.h and MacroAnalyticShaders.h: overlapping grain
  union, deterministic jitter, shared primary/micro-shadow bounded swept
  candidate envelope, earlier projected-pixel visibility, grazing-angle
  fade. Resolved grain pigment and normals no longer magnify or duplicate
  aggregate texture detail. Legacy layouts retain prior limits.
- MacroReliefGpu.h, MacroReliefRay.h, MacroReliefShaders.h,
  MacroCompositeShaders.h, GpuMaterialState.h: fine-height parameters
  packed in existing height-only uniform fields, seeded periodic subcell
  height, depth and normals, Gram-inverse basis for moderate deformation,
  opt-in two-sided tracing. CPU oracle uses undeformed chart. No new
  texture slot, mesh or enlarged uniform ABI.
- Renderer3D.h/.cpp, Shaders.h: metric shadow precision controls,
  shadow world texel diagnostic, stable receiver plane for displaced hits.
  Defaults preserve the old general shadow configuration.
- Bench.h, MacroFlyCamera.h, PhysicalSkyShaders.h: smaller near clip,
  actual clear-depth sky test, adaptive local shadow projection, diagnostics.
- tools/renderbench/macro_sand_grass.py: 512 maps, 32 mm aggregate tile,
  0.16 mm grain cell, 0.24–0.32 mm grain diameters, density 1, layout 5,
  0.22 mm max height; leaf 4x2 fine subdivisions / 5 um amplitude,
  two-sided; revised sun direction, 8192 shadow map, 0.004 m softness,
  0.45/0.9/3 m local radius, 0.10 m lateral padding, 0.75 m near/far
  padding and 0.35 texel bias.
- tools/renderbench/verify_macro_sand_grass.py, demo run.command:
  validate authored parameters and native shadow resolution; new shadows
  mode captures two camera poses with sampling enabled/disabled,
  fixed exposure and frozen time. Compare darkening in the ROI.
- tests/render/macro_material.cpp, macro_analytic.cpp,
  macro_renderer_materials_metal.cpp: parsing, dense coverage, grazing,
  determinism, micro-shadow, periodic fine-height and native depth
  regressions including both leaf faces and 0.65 mm approach.

## Executed independent numerical checks (not native tests)

A standalone JavaScript evaluation of the same authored seeded faceted
union at 65,536 vertical sample points:
- Previous layout 4: 29.808% hit coverage, no overlapping projections,
  nominal 5,408,329 sites/m2 (before its density mask).
- New layout 5: 99.475% hit coverage, 84.358% samples with overlapping
  projections, nominal 39,062,500 sites/m2 (~7.22x pitch-derived density).
- Sampled swept windows: max 56 cells, below the 64-cell bound.

Independent clipped-ray checks, 4096 samples per angle:
- cosine 1.0: 4075 hits
- cosine 0.08: 4096 hits
- cosine 0.025: 4092 hits

These numbers characterize the mathematical model, not compiled shaders,
actual rendered pixel coverage, visual quality or GPU performance.

## Native acceptance pending

New C++ compilation, full generated-asset execution, native shader compilation,
native test suite, Metal screenshots and GPU timings have NOT been run in
this connector-based session. No PASS or visual-quality claim. The previous
revision was run by the user on Mac. Main is not merged.

The dense union is an analytical upper surface, not volumetric grain
simulation or a pile of explicit meshes. All positive relief is limited by
the original raster coverage; extreme grazing, severe deformation and
unsupported routes may still reduce relief or fall back. The normal-derived
substrate requires successful bake/resource admission. The new density and
8192 map can increase GPU cost. Leaf fine relief is not a finite volumetric
leaf thickness or expanded silhouette. A single local sun map is not a
cascade system and does not shadow the entire 46 m trail.

## Run on Mac from the existing checkout

    cd "$HOME"
    K="$BUILD_VOLUME"
    [ -d "$K" ] || K="$BUILD_VOLUME"
    cd "$K/AIVERSE-macro-sand-grass"
    git fetch origin demo/macro-sand-grass-20261201
    git checkout --detach FETCH_HEAD
    bash demos/macro-sand-grass/run.command review

For native verification:

    bash demos/macro-sand-grass/run.command stills
    bash demos/macro-sand-grass/run.command shadows

Output: $BUILD_VOLUME/AIVERSE-builds/macro-sand-grass/{captures,shadow-captures,run.log}.
Next: compile, run actual regressions, inspect the close/grazing leaf and
sand captures, measure GPU time, check grass contact/penumbra quality.
Do not merge until native evidence is green.
