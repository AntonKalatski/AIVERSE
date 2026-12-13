# Stage 44.5f10e4y — Diagnostic coarse camera / original caster raster split

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `2b409f29db53f59cf834fa35b723aeb88ac7510b`.
Implementation: `9b3c472cd1fc07c3c4f1ada70009301c153dfc7f`.

## Implementation

- `engine/render/SunVsmResidentRasterPolicy.h`: explicit renderer-private ordinary / original shadow-and-auxiliary / camera receiver roles. Role permission precedes auxiliary frustum reculling and reflection selection. Ordinary items preserve previous behaviour; the original is never a primary camera receiver, and the coarse alias is never a conventional shadow or non-main colour source. Primary material/surface capture uses the camera receiver.
- `engine/render/Renderer3D.h`, `engine/render/Renderer3DModels.cpp`: explicit diagnostic-only `submitDiagnosticSunVsmCoarseResidentPacket` checks the independent coarse receipt and checked borrowing context before source capture; refuses unsupported LOD, indirect, instancing, capture, RT, automatic AO, graph and procedural macro routes. Exactly one full original VSM source capture, one original conventional raster packet with main visibility suppressed, one selected indexed alias with no cast shadow. The exact resident marker remains unavailable to coarse. The original source and immutable packet/sidecar remain externally retained through CPU replay and GPU fence. No new GPU allocations or automatic host enablement.
- `tests/render/strata_portable.cpp`: exhaustive phase/view/auxiliary/capture role matrix.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: native planar quad 4-to-2 indexed triangle selection, prepared corner IDs, mismatch refusal, matching original caster cohort with zero page writes, explicit cohort refusal, encoded camera index counts, unchanged ordinary shadow triangle count, RGBA8 fallback parity within one unit per channel, and actual asynchronous conventional Depth32Float byte equality with non-clear finite coverage. Exact receiver test retained.
- Updated `docs/agents/strata.md`, `skills/visuals/aiverse-strata/SKILL.md`, `docs/features/virtual-sun-shadow-maps.json`, `docs/devlog/systems.json`.

## Verification and limits

GitHub source anchors and implementation diff inspected; both modified JSON files parsed; implementation branch ref updated with expected prior SHA, without force. Compilation, recorder execution, Metal/Vulkan native tests, actual depth/colour readbacks, reflection/probe raster, catalog and feature checker NOT RUN. The 4-to-2 fixture is a test of a planar source, not a certificate for arbitrary coarse surfaces. The diagnostic coarse packet deliberately uses ordinary receiver shading, even when the borrowed atlas is admitted. No native performance measurement. Main unchanged and not synchronized. Full native checkout/build is unavailable in this session.

On an existing configured native build with AIVERSE_BUILD_STRATA=ON (use the approved build volume through the caller's BUILD_DIR):

```sh
cmake --build "$BUILD_DIR" --target aiverse_strata_portable_tests aiverse_sun_vsm_renderer_casters_metal --parallel
ctest --test-dir "$BUILD_DIR" --output-on-failure -R '^(strata_portable|sun_vsm_renderer_casters_metal)$'
python3 tools/skills/catalog.py check
python3 tools/agents/check_feature.py docs/features/virtual-sun-shadow-maps.json --ready
```

For Vulkan substitute the native target and CTest name ending in `_vulkan` on a configured supported build; skip is not acceptance.

Next: validate this exact diagnostic stage natively and fix any failures; add real reflected/probe source isolation (including both culling settings), spotlight/far-shadow parity. Only then add a separate coarse virtual receiver admission marker and actual GPU pixel/atlas fallback evidence; keep exact and coarse permissions separate and GameClient coarse OFF until native tests and owner benchmark pass.
