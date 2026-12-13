# Handoff: stable CI on main, Stage 3 (2026-12-12)

- Branch: `claude/ci-stable-genre-1797098848`, stage commit `d7402829a4d913f182fd094f2a6f7a01effcba48`
- Changed paths: `.github/workflows/ci.yml`, `docs/agents/build-monitor.md`

## Evidence: first main run that was not cancelled (run 48977062688, 7e175378)

- Green: Layer dependencies, Linux x64 gcc, Linux arm64 gcc, MinGW, Android, Web, Plugins Android/Steam/iOS.
- Windows MSVC: 816/818. `studio_plugin_manager` (tools/studio-plugins/sign.py writes JSON without
  encoding="utf-8", cp1252 on Windows) and `lockstep_mcp` (line 90, "project-relative" error text
  missing on Windows). Both are code bugs on main, routed to their owners.
  `render_model_parallel_jobs` passed this run.
- Linux x64 clang: hosted runner shutdown signal during Vulkan CTest block (not a test failure).
- genre-native: cancelled at its 60-minute timeout.
- macOS + iOS: still running at 18:06 UTC.

## Change

genre-native timeout 90 minutes, ccache (env launcher for standalone CMake projects). actionlint: no new findings.

## Next step

Watch the next main run; owner registers the Mac runner.
