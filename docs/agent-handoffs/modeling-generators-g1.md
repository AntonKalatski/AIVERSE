# Handoff: modeling generators and seeded variants (4.1.0)

Branch: `claude/project-thread-7ysp1e`. Roadmap item `modeling-generators` (system studio, target 4.1.0).
Feature manifest: `docs/features/modeling-generators.json`.

## Commits

- `c46a71c0` G1 core: `libraries/modeling/Generators.cpp`, `libraries/include/aiverselib/modeling/Generators.h`,
  geometry kinds `boxes`/`skeleton`/`foliage`, generator nodes expanded before parts, Lua `generator{}`/`generate()`,
  test `tests/modeling/generators.cpp`.
- `981cd3c7` G2: GPU twin `libraries/include/aiverselib/modeling/GpuGenerators.h` (catalog `modeling.generator_mesh`
  Tolerance, `modeling.generator_layout` exempt), MCP `apps/editor/core/ModelingGeneratorOps.cpp`
  (`modeling_generators`, `modeling_generate`, `modeling_variants`), Studio
  `apps/studio-web/src/panels/ModelingGenerators.tsx`, examples `examples/modeling/generators/*.lua`, docs, skill.
- `cc6dac1b` merge of `origin/main` (M9 curves) and curve use: fence `path` accepts a curve object
  (`sampleCurve`, resampled by post spacing), spiral stairs get a `handrail` node (circle swept along a
  Catmull-Rom curve through the post tops).
- `0c25399c` garden example fences a rounded rectangle curve; docs sentence on curve paths.

## Evidence (real runs, Linux GCC Release, container)

- `docs/evidence/modeling-generators-0c25399c.json` / `.log.txt`: ctest
  `modeling|model_inspector|surface_proxy|compute_twin_catalog|compute_gpu_vulkan|compute_gpu_gles` 21/21 passed,
  including `modeling_generators` (874 checks), `modeling_authoring` (650 checks), `modeling_curves`.
- GPU twin on lavapipe (Vulkan) and llvmpipe (GLES, `EGL_PLATFORM=surfaceless`): position error ≤1.9e-6,
  normal/uv ≤9.1e-5 (≤1.8e-7 after the Metal fix below) for 400 boxes, 600 tubes (3/7/16 sides), 500 cards.
- Studio web: `npx tsc --noEmit` clean.
- Devlog frames `docs/devlog/media/2026-12-12-modeling-generators/*.png`: engine CPU model renderer
  (`aiverse_modelview --headless-capture cpu`) on generated GLBs.

Not run: Metal, Mac quick gate, Windows, Android, Studio host, full test suite, Vite build.

## Notes

- Generators are authoring code: float geometry, no simulation state, so no `Real`/fixed point. Seeds are integer
  SplitMix64; the same kind, parameters and seed always give the same document.
- Volume noise seeds must stay in 0..1000000; generators draw them with `integer(0, 999999)`.
- Never range-for over `items()` of a temporary Json (see `nodesOf`/`materialsOf`).

## Next step

Mac quick gate (Metal twin) via the coordinator, then squash into `main` on the user's decision; at landing flip
`modeling-generators` to `done` in `docs/devlog/systems.json`, set the devlog entry `commit`, run
`python3 tools/site/build.py feed` and check the `Site` workflow.

## Metal fix (2026-12-13)

Mac gate on main e359615c failed `compute_gpu_metal`: "GPU generator boxes vertex 104 ... normal/uv error 1.05".
Element 4 of the fixture has taperX = 0, so its top face collapses to a line; the face normal was the cross product
of two parallel world-space diagonals, i.e. normalized rounding noise that differs per device. Fix in `Generators.h`
and `GpuGenerators.h` (same formula): the normal is taken from the local (unrotated, untranslated) corners, where such
a face is exactly degenerate, falls back to the face's nominal axis, and is then rotated. Box normal error on
lavapipe/llvmpipe dropped from 9.1e-5 to 1.8e-7. Regression check in `tests/modeling/generators.cpp` (878 checks).
Linux: modeling|compute_twin_catalog|compute_gpu_vulkan|compute_gpu_gles 22/22 passed. Metal rerun pending (Mac gate).
