# SpectraFX runtime errors surface in Studio (2026-12-05)

Branch: `fix/spectra-error-surface-dec05`. Code commit: `5fea7b7b5ac3532096fb8dc24bd3796df27cc7f8`.

## Why
The Metal hybrid shader compile bug (fixed in main by the hybrid squash) failed silently:
`StudioSpectraSources::error()` was never read, and the renderer only said "resource admission failed".

## Change
- `engine/fx/SpectraGpuVolumeRenderer.h`: a pipeline failure now reports
  `Volume render pipeline unavailable (<variant> variant): <Device::lastError()>`.
  It is capped at 800 characters and includes the backend compiler message.
- `engine/fx/SpectraSceneVolumeWorld.h`: `effectErrors()` holds the latest admission, tick or HDR-draw failure for each
  authored effect. The functional batch uses `(functional batch)`. A successful draw clears that entry.
- `apps/studio-native/StudioSpectraSources.h`: `status()` returns `{error, effects}`. It merges definition and parameter errors
  with the volume world's per-effect errors.
- `StudioScene::spectraSceneStatus()` is published with every Scene frame (`FrameOutputs::spectraStatus`).
  `StudioHost::publishSceneFrame` passes it to `StudioSession::setSpectraSceneStatus` and sends `document.changed`
  when the status changes.
- `apps/studio-native/StudioSpectraErrorReport.h` handles each status update:
  - Console: one line for each new, changed or recovered error, with source `spectrafx`.
  - Inspector: a read-only "Runtime error" field on the VFX Renderer, and the component note points to it.
  - MCP: every `fx_graph_*` result gets `sceneErrors` `{effect: error}`, `sceneError` (general) and
    `effectSceneError` for the requested `name`. This covers both the Studio UI route and the agent-link route.
- Skill `skills/visuals/aiverse-spectrafx/SKILL.md` and `docs/agents/spectrafx.md` are updated.

## Tests (real Mac, Metal, Release, SHA 5fea7b7b5a, job 85)
- `studio_spectra_error_report`: PASS on Mac. It also passed locally on Linux, compiled with Json and Fixed only.
  It checks logging once per change, the recovery line, the general-only line, annotation of `fx_graph_*` results
  only (not other ops, not error results), and clipping.
- `spectrafx_metal_scene_effect_errors`: PASS. A draw failure is attributed to its effect and a valid draw clears it.
- `spectrafx_metal_functional_hybrid`: PASS. `studio_preview_gpu`: PASS. This build links the changed StudioScene.
- Live Studio, via the job-46 driver plus a SpectraSource whose graph does not exist:
  - `fx_graph_get` for `fn_hybrid` returned
    `sceneErrors={"fn_missing":"Missing or oversized SpectraFX graph: fn_missing"}` and the same `sceneError`.
  - `fx_graph_list` returned the same `sceneErrors`.
  - The hybrid itself reports no error.
- Not verified live: the Console line and the inspector field. Studio's Console is not mirrored to stdout, so those
  paths are covered by the unit test plus a source review. Vulkan was not run.

## Next
MAIN: squash.
