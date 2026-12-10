# Issue #319: whole-ladder no-gain recovery and failed-up hysteresis

## Implementation
QualityGovernor remains the single frame-time governor. Preserve the existing absolute FPS ladder and resolution behavior. When minimum FPS is met, wait at the exhausted ladder for 70 seconds of relative-only slow windows without >=5% overall improvement, then restore one rung per update and suppress relative downsteps until workload changes >=15% or the minimum is missed. Failed ordinary recovery is retried only after 10% additional headroom at the same depth. Reset clears per-match state. No genre dependency, new external dependency or GPU API change.

## Files
QualityGovernor.cpp/.h, tests/tests_view.cpp, lighting contract and skill.

## Verification
Added synthetic Nord 2, iPad, delayed-gain and absolute-overload scenarios. Existing absolute/material/resolution tests retained. No C++ compilation, device benchmark or skill catalog run in this session. Thresholds are initial policy choices, not device-validated; verify on Nord 2, iPad A16, iPhone 8 and A05s. Keep issue open until tests and device verification.
