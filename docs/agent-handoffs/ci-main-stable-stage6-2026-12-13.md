# CI on main stable — stage 6 (2026-12-13)

- Stage commit: e73df72213ae7deddc78b6c3eb2bf9a1170c2255 (branch claude/main-build-fixes-1797155105)
- Cause: on aiverse-mac the "macOS + iOS" job's universal Xcode build took ~2 h per push (runs
  49031867070, 49049240714; 49073002408 still building after 3.5 h). The single own runner was busy,
  so perf-regress runs on main queued for hours and no baseline could be recorded.
- Change (.github/workflows/ci.yml, macos job): on the own Mac build arm64 with Ninja Multi-Config,
  or Unix Makefiles when Ninja is not installed (the Mac had no ninja in the perf-regress log), with
  ccache via the root CMake launcher when installed, in a kept tree (build/macos-ninja or
  build/macos-make). MAC_BUILD/MAC_BIN carry the tree to tests, bot matches and aiversebuild.
  Hosted/dispatched runs keep `cmake --preset macos` (universal Xcode).
- Evidence: actionlint clean for the change (one older SC2010 warning elsewhere in ci.yml). Runtime
  effect visible on the next main push on aiverse-mac.
- Coverage note: the x86_64 slice is no longer compiled on push; it is still built by release
  packaging and by a hand-dispatched CI run on hosted macos-15.
- Next: confirm the first Makefiles build time and the incremental one; then perf baseline.
