# Agent rules: Terminal build monitor, warnings/errors reporting

Moved verbatim from AGENTS.md on 2026-11-21 (AGENTS.md keeps the cross-cutting rules; this file is
mandatory reading before working in this area). Newest entries are at the end.

## Stage 75 — universal terminal build monitor + isolated Place triage (2026-11-19)

- New `tools/aiverse-progress.py` (code commit
  `d83716dcd835df40c7861828a92064e961a63bc6`): standard
  library Python 3.8+ CMake/CTest wrapper, animated ANSI terminal
  dashboard, CTest active names and elapsed duration, bounded recent
  output/warning counts, plain CI fallback with 15s heartbeat, preserved
  unabridged per-stage logs and `summary.json`, real exit codes.
- **Actually tested on a local isolated Linux CMake fixture**, not
  AIVERSE: configure/build/smoke CTest 2/2 PASS, deliberate no-tests
  and failing-test exit 8, 16s silent test printed `[alive]`
  heartbeat at 15s. `py_compile` PASS; GitHub blob SHA matches
  the exact locally tested file. macOS ANSI UI remains unverified.
- **User's Stage74 re-run**: `skill_audit` PASS (0.42s),
  `place` FAIL after 309.14s, tick avg **8.110ms** (threshold
  `<5.0ms`), worst 19.245ms; all other 51 Place internal
  checks passed. This is an isolated CTest run after
  `RUN_SERIAL TRUE`, so contention with other CTests is no
  longer an adequate explanation. Do NOT relax the threshold.
- Next: test `place` in a separate optimized Release build with
  the monitor and examine `CMAKE_BUILD_TYPE`, actual Mac architecture/
  Rosetta and then phase profile PlaceServer if needed.
- This stage changes tooling/docs only; no engine PHYSIS/NEREID,
  physics, network, ECS or genre API changes. PR #25 remains Draft.
- Guides: `docs/aiverse-build-monitor.md`,
  `docs/agent-handoffs/physis-stage75-progress-monitor-place-2026-11-19.md`.

## Universal AIVERSE Build Monitor warnings/errors (2026-11-19)

Tool `tools/aiverse-progress.py` now keeps a **pinned colored**
Warnings/Errors panel in interactive Terminal, a diagnostic count
for each configure/build/CTest stage and a complete timestamped
`diagnostics.log` plus `summary.json`. The display retains
recent compiler errors even if later warning lines arrive.
Warn/error counts are matching *output lines*, not distinct compiler
diagnostics. Warnings do not automatically cause build failure.
Python regression CTest `tool_aiverse_progress` is registered
when `AIVERSE_BUILD_TESTS` and Python interpreter are available.
Source commit `47a320624a118d3f5dd23a7e9d4c81d58e095676`.
Only the monitor/test CMake and docs changed, not engine runtime.
Local standalone Python unittest 3/3, standalone CMake CTest 1/1
and CMake warning/success-log integration passed. Actual
AIVERSE macOS Terminal UI is **NOT RUN**. Guide:
`docs/aiverse-build-monitor.md`; handoff:
`docs/agent-handoffs/physis-stage76-build-monitor-diagnostics-2026-11-19.md`.


## CI on main: no cancellation, compiler cache, own macOS runner (2026-12-12, 4.1.0)

Roadmap `build/ci-main-stable`. Before this change every CI run on `main` was cancelled by the next
merge (pushes every 3-10 minutes, a full run takes about two hours including runner queueing), so
`main` never had a finished run.

- `ci.yml` concurrency keeps `cancel-in-progress` for branches and PRs but not for `main`: one run
  proceeds and GitHub keeps only the newest pending run, so each finished run covers all pushes up
  to its commit. Do not turn cancellation back on for `main`.
- `ci.yml` ignores pushes/PRs that touch only `site/**` or media files.
- Linux, MinGW, Android and Steam-plugin jobs restore a ccache cache (`hendrikmuhs/ccache-action`);
  only `main` saves it, PRs read it. CMakeLists already uses ccache as the launcher when it is on PATH.
  Windows MSVC (Visual Studio generator) and Web are not cached.
- `aiverse-postmerge-full-validation.yml` runs nightly (02:00 UTC) and on demand, no longer per push.
- Flake hunting: dispatch `ci.yml` with `repeat_tests=<ctest regex>` to repeat those tests up to 50
  times on Windows MSVC (open case: `render_model_parallel_jobs` exits 0xc0000409 on Windows only).
- Own macOS runner: `.github/scripts/setup-mac-runner.sh` installs a runner named and labelled
  `aiverse-mac` on the build volume. The `macos` and `plugins-ios` jobs use it for push and dispatch
  runs once the repository variable `AIVERSE_MAC_RUNNER` is `1`; otherwise they stay on `macos-15`.
  Pull requests never run on the own Mac (public repository, fork PRs).
- 2026-12-12 follow-up: after the merge the main run still waited hours for runners. Cause: about
  45 queued or running `pull_request` runs of PRs that were already merged or superseded (one PR per
  stage from the same branch puts each PR in its own concurrency group). PR runs now group by head
  branch (`github.head_ref`), and `ci-cancel-closed.yml` cancels unfinished runs of a PR when it is
  merged or closed.
- 2026-12-12: first finished `main` run since the change (7e175378): 10 of 13 jobs green. `genre-native`
  hit its 60-minute limit on a cold build; now 90 minutes plus ccache (launcher via environment for its
  standalone CMake projects). Linux x64 clang lost its hosted runner (shutdown signal) during the Vulkan
  CTest block; watch for a repeat before changing test parallelism.
- 2026-12-12 21:20: hosted `macos-15` held the `main` group for 5+ hours (universal Xcode build still
  compiling; no successful hosted macOS CI job in the last 60 completed runs). The macOS jobs now run
  only on the own Mac (push/dispatch with `AIVERSE_MAC_RUNNER=1`) or on hosted runners for manual
  dispatch, with a 240-minute limit. Determinism compares the platforms that produced checksums.
- 2026-12-12 (4.1.0, roadmap `build/ci-perf-regress`): `perf-regress.yml` runs `tools/perf/pose_regress.py`
  on `aiverse-mac` per push to `main`: walk poses of every recipe with `walk.poses`, frame pacing and stills
  against a baseline kept in the runner workspace (`$RUNNER_WORKSPACE/perf-baseline`, outside the checkout).
  The baseline changes only on dispatch with `update_baseline`. Frame times are noisy while the Mac quick gate
  runs on the same machine; re-run before treating a lone timing failure as real.
