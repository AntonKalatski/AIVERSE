# CI on main stable — stage 8 (2026-12-13)

- Stage commit: d73ca323ed37d1b63784676c45deeabfe4424ac9 (branch claude/main-checks-1797189899)
- Main CI 49139195842 (6f519a77): every build passed; test failures:
  - compute_twin_catalog (all platforms): engine/ui/UiTouchScroll.h has an exempt marker but no catalog
    row -> row ui.touch_scroll (Exempt) added. check_twin_catalog OK (177 algorithms).
  - Layer dependencies: AIVERSE_MOTION_PROVIDER_HOME unlisted, docs stale -> listed, --update. 0 problems.
  - studio_plugin_manager on aiverse-mac: plugin main.js CRLF in the kept checkout -> new own-Mac step
    re-checks out files that are i/lf + w/crlf (skips eol=crlf files). Checked locally: a CRLF main.js
    is restored to LF; studio_windows.cmd (eol=crlf) untouched.
- Routed (not this area): Windows MSVC python tests (telemetry_server WinError 32, audio_sound_gen_mcp /
  asset_packs cp1252 decode, release_tools path check, cloud_build, motion_director_ops provider,
  tool_playtest WinError 193, webgpu_web_graphics_settings); Linux rt_denoise/rt_hit_lighting_vulkan
  aborted after 150 s (lavapipe); video_mocap_lift arm64 tolerance; iOS plugins CocoaPods CDN HTTP2.
- Next: perf baseline after a green perf-regress run (stage 4 of ci-perf-regress).
