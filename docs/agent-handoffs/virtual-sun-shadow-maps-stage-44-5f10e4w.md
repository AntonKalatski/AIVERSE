# Stage 44.5f10e4w — Opt-in exact resident STRATA LENS host integration

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `5d8c9f6243c19211f4f553869cd123fca1ce0cba`.
Implementation: `7c7d5dfb82f64bcd6d489154cb64dc308d21a9eb`.

## Changes
- CameraRenderPipeline, CameraRuntimeHost and CameraClientAdapter: optional CameraCompletedView callback propagated through the prepared / feedback camera lane, invoked after post resolution, managed AO completion and endPass. Existing afterScene remains inside the live pass. No gameplay dependency.
- GameView: expose explicit resident checked replay/finish wrappers, retain existing complete finite-scene eligibility. Configure pre-upload leaf proof only when fixed-terrain, checked LENS and checked LENS STRATA flags are all enabled.
- GameClient: enable exact STRATA receiver packet submission only for the already gated checked benchmark plus AIVERSE_VSM_CHECKED_LENS_STRATA=1. Disable instancing within that scoped model policy only. Original per-instance fallback and ordinary policy restoration remain. Log actual resident_strata_draws. Complete CPU detachment after each camera; refusal retains ownership and disables further exact packet attempts for that replay. Retry at the next frame boundary before live reload and at shutdown; failure to detach at shutdown fails closed. No ordinary production activation.
- GeometryScene: reject transactional replacement before staging allocations while resident tickets remain CPU-attached.
- STRATA skill, agent contract, feature manifest and roadmap updated.

## Evidence and limits
Reviewed base and replacement anchors, parsed roadmap and feature manifest JSON, checked unique manifest paths, reviewed GitHub diff and verified branch update. C++ compilation, CTest, Metal/Vulkan, actual GameClient benchmark, catalog and feature checker NOT RUN. New host route exact finest only, complete immutable resident sidecar, no compact/streamed/partial sources. No measured triangle or time savings. Exceptional device-loss / detachment failure paths require native verification. Main unchanged and not synchronized.

## Next
Build GameClient plus strata_portable and sun_vsm_renderer_casters_metal with STRATA enabled. Verify normal LENS and the explicit benchmark A/B with AIVERSE_VSM_FIXED_TERRAIN=1, AIVERSE_VSM_CHECKED_LENS=1, AIVERSE_VSM_CHECKED_LENS_STRATA=1 and AIVERSE_LENS_LOG=1, using complete resident STRATA with mergeClusters:false and the existing geometry/terrain benchmark settings. Require nonzero resident_strata_draws, matched cohort, zero extra page writes, correct images and bounded drain through reload/shutdown. Only then add coarse receiver geometry with independent full-original conventional shadow fallback and actual triangle-count savings.
