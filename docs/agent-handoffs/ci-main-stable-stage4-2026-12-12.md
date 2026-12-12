# Handoff: stable CI on main, Stage 4 (2026-12-12)

- Branch: `claude/ci-stable-macos-1797110596`, stage commit `b7d41870bb5285ba41db35ae801639b628dc7794`
- Changed paths: `.github/workflows/ci.yml`, `docs/agents/build-monitor.md`

## Finding

Run 48977062688 (main 7e175378): every job but macOS finished by 18:06 UTC. The hosted macOS job was
still in "Build (universal, Xcode)" at 21:20 UTC (started 16:08) and kept the main concurrency group
busy, so all later main runs stayed pending or were replaced. No hosted "macOS + iOS" job succeeded in
the last 60 completed CI runs.

## Change

`macos` and `plugins-ios` run only on the own Mac (push/dispatch, `AIVERSE_MAC_RUNNER=1`) or on hosted
runners for manual dispatch; 240-minute limit. Determinism runs when Linux succeeded and compares the
checksums that exist. actionlint: no new findings. NOT RUN: a CI run with this change.

## Next step

Owner registers the Mac runner; until then macOS coverage is the Mac quick gate plus manual dispatch.
