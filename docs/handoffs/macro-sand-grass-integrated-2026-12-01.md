# MACRO sand/grass outdoor integration — 2026-12-01

Branch: demo/macro-sand-grass-20261201. Previous stage: 52aa1196. Implementation and README checkpoint: 23a147f048b59a00d8240a156cc4530e0a1a2eb3.

## Delivered
- Native forward MACRO + thin-sheet subsurface shading. Existing thickness texture slot reused; displaced UV and explicit gradients preserved for the analytic path. Other SSS modes and unsupported replay paths remain excluded.
- MACRO + LumaWeave dynamic probe GI via separate resource slots; MACRO keeps U6 and tex13, GI uses U7 and tex14. With the built-in WindRig vertex graph, wind tables use tex14/15 and GI tex16. Capacity admission is explicit (17 texture slots for the combined route). No arbitrary graph support.
- Existing WindRig authoring and packing API, metric blade UVs, per-blade nodes, rooted deformation, native raster shadows. Conservative bounds and temporal rejection retained.
- Physical sky, atmospheric scattering, cloud and shaft configuration, common sunlight, HDR, AO, auto exposure, temporal resolve, bloom, color grading and SMAA. No DOF or motion blur in the microscopic review.
- Fixed per-scene auto-detail reset and actual HDR camera jitter; exposed native execution counters for sky and granular/thin/wind MACRO families.
- Auto/Off comparisons keep lighting, geometry, wind, material inputs and resolution identical; freeze presentation time and select the same CPU-issued native render route. CPU dynamic GI uses 180 probes and rest-pose geometry.
- Added CPU shader composition regression and native thin-sheet relief regression. Capture verifier requires actual execution evidence, not merely authored effect settings.

## Files
See branch comparison against 52aa1196. Core changes: engine/render/{MacroAnalyticShaders.h,Renderer3DModels.cpp,Renderer3D.h,Renderer3D.cpp,Prisma.h,Prisma.cpp}; apps/renderbench/{Bench.h,ModelWindRigHost.h}; tools/renderbench/{macro_sand_grass.py,verify_macro_sand_grass.py}; tests/render/{macro_material.cpp,macro_renderer_materials_metal.cpp}; demos/macro-sand-grass/{run.command,README.md}.

## Mac Studio acceptance
Run from the demo worktree with a clean working directory. All generated assets, build output and captures remain on BUILD_VOLUME.

```bash
git fetch origin demo/macro-sand-grass-20261201
git checkout --detach FETCH_HEAD
bash demos/macro-sand-grass/run.command assets
bash demos/macro-sand-grass/run.command stills
bash demos/macro-sand-grass/run.command review
```

The stills mode generates seven Auto/Off image pairs and validates native reports; it should fail if an expected active path falls back. Review is interactive. For targeted native regressions, enable AIVERSE_MACRO_GPU_TESTS in the CMake build and run CTest macro_material and macro_renderer_materials_metal (including the pooled variant when available).

## Verification status and limitations
Source commits and regression changes authored; native compilation, Python generator execution, Metal runs, screenshots and performance measurement NOT RUN in this connector environment. No claim of green tests. Direct LUMA MRT lighting, SSR, RT reflections, reflection probes, virtual texturing, local tiles and general temporal receiver replay are not part of this combined route. GI bounce uses static/rest-pose geometry, not animated blade or per-grain GI. Locally nonmetric/deformed charts may fall back on individual pixels, and arbitrary graph/deformation support is not certified. Leaf thickness uses the existing SSS thickness path rather than a new spatial thin-transmission fraction. Captures certify active family routes, not every pixel or perceptual quality. The directional authoring map remains available but no dedicated anisotropic fiber BRDF was implemented.

Next: native build, run capture acceptance, inspect actual near views of grain/leaf relief and temporal stability, profile and fix any native regressions before merging. Main remains untouched.
