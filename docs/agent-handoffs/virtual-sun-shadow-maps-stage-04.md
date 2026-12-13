# Virtual sun shadow maps — Stage 04: native depth atlas acceptance fixture

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Implementation commit: `6b5f0c13c1bc066def821035817e109ced9d9cec`.

## Source implementation

- `tests/render/sun_vsm_depth_atlas_gpu.cpp` uses the real production RHI and stage 03 `SunShadowDepthAtlas` on a two-page 256x128 depth target. It uses ordinary checked depth raster pipelines and the owner's actual page clear, not a native API-only or mocked clear.
- First draw fills two neighboring 128x128 tiles with depths 0.25 and 0.5. Advance real offscreen frames until both page fences have completed and the shared table is published; request exact native D32 float readback. The idle camera must stop scheduling new draws.
- Dirty an interior region of the first page (without touching its neighbor). The next page write covers half that page with a farther depth 0.75. Its other half must read exactly 1.0; the entire untouched tile must remain bit-identical to the previous native depth readback. Assert 2 original page jobs and exactly 1 dirty-page job, no failure, no pool growth. Do not equate this two-tile test with campus-scale performance.
- CMake registers `sun_vsm_depth_atlas_metal` on macOS and `sun_vsm_depth_atlas_vulkan` when desktop Vulkan RHI is built, with the regular unified runner. Metal links the production runtime archive rather than recompiling GfxMetal or stubbing its asset reader. Vulkan returns CTest skip 77 only if device creation is unavailable. Unsupported persistent atlas/readback or failed pixel checks on an admitted device fail, not pass.

## Changed paths

- tests/render/sun_vsm_depth_atlas_gpu.cpp
- CMakeLists.txt
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-04.md

## Verification

- Source commit/ref update confirmed. Compilation, mock and native tests: **NOT RUN**. The repository API session has no local checkout; a read-only Git remote probe in the command environment failed DNS resolution. No Mac or Metal runtime, no native screenshot or depth evidence. No CI or full gate PASS claimed.
- Suggested focused CTest selection (after building the corresponding default targets on the branch): `ctest -R '^(sun_vsm_clipmap|sun_shadow_cascade_settings|sun_vsm_depth_atlas(_metal|_vulkan)?)$' --output-on-failure`. Actual Mac merged-tree quick suite remains mandatory.
- Native test is a regression fixture, not acceptance evidence until run. The stage 03 RHI depth overwrite changes are uncompiled. Source-only features remain pending; do not activate or merge VSM.

## Next

Connect actual visible receiver feedback and stable sun-space projection to Renderer3D, including caster completeness/revision tracking and checked page draws. Add shared GLSL/MSL virtual lookup and cross-page filtering with conventional fallback; integrate QualityGovernor and authored switch only when actual GPU path exists. Complete Studio/MCP stats, platform fallback, Cooper Camden captures and timing acceptance. Feature manifest/roadmap remain in-progress.
