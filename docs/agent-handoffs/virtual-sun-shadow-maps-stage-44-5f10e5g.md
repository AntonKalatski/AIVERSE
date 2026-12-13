# Stage 44.5f10e5g — Routed per-camera timing

Base: 88a2dc8fc40864e14a5f359d1ab23674aed613d4. Branch feature/virtual-sun-shadow-maps.

CameraRenderPipeline optionally records bounded asynchronous GPU scope timings through the device router, with camera, frame, fence, dimensions and actual mode labels. Scope covers beginScene through post/AO completion and endPass, excludes target acquisition and final screen composite. CPU duration is wall-clock submission interval, not GPU duration. Pending tickets canceled on disable/shutdown; invalid/expired samples not usable as cost evidence. GameClient opt-in AIVERSE_VSM_CHECKED_LENS_TIMING=1 plus existing checked LENS flag logs completed samples; mode 0 ordinary/unmatched, 1 original, 2 exact, 3 coarse conventional, 4 coarse directional, 5 mixed. No automatic selection or production enablement. Unsupported/refused scope produces no measurement.

Verification: source edits only; compilation, native GPU tests, actual timing, catalog/feature checks NOT RUN. Main unchanged. Next: native compile, router/exception lifetime tests, actual A/B measurement and conservative cost policy.
