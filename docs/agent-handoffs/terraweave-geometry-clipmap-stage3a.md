# TerraWeave Geometry Clipmap — stage 3a handoff

Branch: `feature/terraweave-geometry-clipmap-20261130`
Prior stage HEAD: e7e4205fc29afce3515c1d8a4d793e7d6d6d4e43

## Source commits

- c3502436b493bb15e1673b50b627be765ea2c9fa — draw data, coarse triangle morph reference.
- cb662d4442789f9935ab39ee1858fc7b31805163 — GLSL/MSL vertex displacement and diagnostic/depth variants.
- 9d993cf329334128a5daaa2bf4ab148a6d482cb5 — bounded GPU owner and lease/fence-safe atlas pool.
- 82ba9a9af6d04dfe1ea08b7e725c91ba767f3ce1 — integer rebasing and strict draw topology validation.
- e684793235062f6977cf40b39d564dabd1cc2aae — identical integer vertex coordinates in both shaders.
- 31186655c4f61990822fee415fb6cde67a02f906 — GPU lease validation API.
- 34b9fc32f9e3b7ae74e9865a431b7602da421c2e — existing Renderer3D custom opaque/sun depth bridge.
- 46fc186f3fe0f6bb9decbd9a66cba183d848f427 — mock RHI contract test source.
- b50914b8cef6606321af1a439d658e8c61959616 — CTest registration.
- 1d3c029adedf95810eb2b4bc49f63b4f786f8f6e — architecture/API documentation.
- bf5806d47597de3a9c929d223bd31fdb49c3c301 — TerraWeave skill update.

## Changed paths and ownership

- engine/render/GeometryClipmapDrawData.h: validated draw uniforms, integer
  world rebase, exact coarse-triangle interpolation and spatial morph.
- engine/render/GeometryClipmapGpuShaders.h: vertex height sampling and
  diagnostic colour/depth shaders.
- engine/render/GeometryClipmapGpuRenderer.h: shared immutable buffers,
  bounded atlas slots, Device allocation budget, CPU leases + actual GPU fences.
- engine/render/GeometryClipmapRenderer3DBridge.h: optional native diagnostic
  submission via existing drawCustomOpaque/drawCustomShadow hooks.
- tests/geometry_clipmap_gpu_test.cpp; CMakeLists.txt.
- docs/terrain/geometry-clipmap.md; skills/world/aiverse-terraweave/SKILL.md;
  feature manifest and API policy.

No ECS, simulation, soil, Caverns, physics, legacy renderer or WorldScene
defaults changed. A diagnostic host can explicitly render a heightfield-only
scene. Production PBR, receiving shadows, reflection/spot/GI/RT/motion/capture
parity and automatic selection have not been integrated. Spatial edge morph
does not by itself prove temporal snap-transition smoothing. The atlas owner
requires a real RHI GPU fence timeline, supported R32F array texture and
explicit shutdown after all captures. Default pool has six slots, bounded to
32. Logical allocation accounting is not physical VRAM measurement.

## Verification

Independent JS mathematical oracle: 270 combinations of quarter sizes and
camera positions; 273240 boundary samples checked for exact world coordinate,
toroidal address, coarse height equality and inner-boundary morph protection.
PASS in the independent model, not actual shader execution.

C++ build/CTest, real GLSL/MSL shader compilation, Metal/Vulkan/GL/GLES
hardware, actual Renderer3D submission/capture, catalog and feature gates:
NOT RUN. Local git ls-remote failed DNS resolution for github.com. Changes
were authored through GitHub connector, not built in a native checkout.
No benchmark, native screenshot or fabricated evidence report.

Focused Mac verification when QA begins:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_geometry_clipmap_test aiverse_geometry_clipmap_height_test aiverse_geometry_clipmap_gpu_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^geometry_clipmap($|_height$|_gpu_contract$)' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next

Stage 3b: reuse canonical terrain PBR and lighting/shadow contracts with
actual pass-specific shader variants, conservative bounds, temporal morph
and motion integration. Then hybrid coverage route (existing adaptive flat
quad path, Caverns and STRATA) with safe fallback; control map/material
palettes, displacement/MACRO, Studio/MCP and real GPU acceptance. Keep the
feature in-progress and do not merge until the native and Mac gates pass.
