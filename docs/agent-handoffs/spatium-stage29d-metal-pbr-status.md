# SPATIUM Stage 29D — GPU-confirmed Metal PBR fallback

Task #341. Branch feature/aiv341_spatium. Previous handoff 33e2a482af9fb53d8bca4c09c5405d08c5ee6f4f.

## Delivered
- Code commit b15b150049aa8f47776ad439b77f7632c924ae3e: `engine/render/StrataMetalIcbProbe.h` adds `ExecutionStatus` and `requestExecutionStatus`. Only a successful same-frame/fence execution on the owning healthy device permits one accepted async diagnostic readback. The callback owns no slot/probe pointer; malformed or failed copy reports Invalid. Slot reuse resets execution/readback state. No raw handles exposed, no runtime admission or replay from readback.
- `tests/render/strata_metal_raster_parity.cpp` samples the existing fine and overflow capture frames after closing the graphics pass. Requires actual GPU status Selected and OriginalFallback, rejects duplicate requests, and waits for both callbacks plus all pixel captures. The existing Renderer3D submission counters and pixel parity remain mandatory. Follow-up 9b29e60dbc0ed93b0b31d46fb1fa540c4e87caba requires verify() to complete before the executable can return success, including non-ICB mode.
- `docs/features/spatium-adaptive-queries.json` and `docs/spatium-migration.md` record scope and pending acceptance. Existing native CTest registration unchanged.

## Actual verification
- Read branch ref and exact Stage 29C commit. GitHub tree/commit creation and non-forced ref update succeeded. Inspected returned code diff and Metal `readBufferAsync` implementation: it rejects an active render/compute/ICB encoder, uses a same-command-buffer staging blit and asynchronous completion. The fixture therefore requests readback after endPass.
- `uname -s`: Linux. `command -v xcrun`: no executable. `git ls-remote --heads https://github.com/chromealex/AIVERSE.git refs/heads/feature/aiv341_spatium`: exit 128 (DNS resolution failure).
- Native compilation, MSL, CTest, physical GPU pixel/status parity, performance calibration and catalog generate/check/list: NOT RUN. No claim that selected/overflow statuses have actually been observed. No full checkout available.

## Limits and next
Default routing unchanged; explicit diagnostic single-item PBR tier only. On physical Metal, enable existing native Metal suite and AIVERSE_SPATIUM_METAL_PBR_PROBE_TESTS=ON, build the existing raster fixture target and run CTest -R '^strata_metal_spatium_pbr_probe$' --output-on-failure. Require selected and original-fallback GPU status messages, zero image differences and exactly one renderer ICB submission per probe frame. Fix native failures before scene-owned multi-item packets, calibrated cost and automatic admission. Keep host fallback and GPU original fallback distinct. No merge to main; exact merged-tree Mac quick gate remains mandatory.
