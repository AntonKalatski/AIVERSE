# Stage 44.5f10e4m — Checked replay preflight fallback and diagnostics

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `a346cf374c9fdcbd22ee382b98d70cd35c80b69c`.
Implementation: `16f36c58b3df657ef854ea744924e2e5ee4e04de`.

## Changes
- `apps/client/GameClient.cpp`: separate the accepted checked-request state from the actual original-geometry replacement state. Restore the saved per-camera model policy before ordinary snapshot replay when independent owner preflight fails, rather than replaying with benchmark LOD/MDI/GPU selection overrides. Keep the override through rendering only when replacement succeeds. Continue logging a requested-but-refused checked replay even when the scope was already reset. Log replacement state and actual per-camera model triangle counter with cohort diagnostics under the existing AIVERSE_LENS_LOG opt-in. The triangle counter excludes terrain/sprites and depth-only passes; not a GPU timing or measurement of STRATA alone.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: count synchronous owner colour packets on wrong-count refusal (zero) and successful resident replay (exactly two tagged original model packets). Existing ordinary, resident STRATA and eligible disk-sidecar call sites exercise the same fixture; no extra GPU atlas writes are still asserted.
- `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: update the existing in-progress roadmap and evidence notes. No public API, save format, resource ownership, production admission or default settings changed.

## Evidence and limits
Read source at the base, checked unique replacement anchors, parsed both changed JSON documents, reviewed the resulting GitHub commit diff and verified branch ref update. C++ compilation, CTest, Metal, Vulkan, GameClient runtime, real capture, performance and catalog/feature checker NOT RUN: no native build execution performed in this session. The new native assertions are not evidence of a passing fixture. The host fallback policy restoration is source-reviewed only, not a GameClient runtime test. Main unchanged and not synchronized in this bounded fix; do not merge without merged-tree Mac quick gate.

## Next
Reuse a compatible Mac build on the designated build volume. Build targets `aiverse_camera_model_snapshot_tests`, `aiverse_sun_vsm_caster_roster_test`, `aiverse_sun_vsm_renderer_casters_metal` with STRATA enabled, plus the actual GameClient consumer. Run `ctest --test-dir "$BUILD_DIR" -R '^(camera_model_snapshot|sun_vsm_caster_roster|sun_vsm_renderer_casters_metal)$' --output-on-failure`. For checked vs ordinary GameClient benchmark capture matching camera/model settings, actual triangle counts, GPU time, frame time, VRAM and pixels; record skipped native branches separately. Do not remove the fixed-terrain/explicit benchmark guard until independent owner completeness, lifetime and performance are proven.
