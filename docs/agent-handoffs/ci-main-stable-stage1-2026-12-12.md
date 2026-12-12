# Handoff: stable CI on main, Stage 1 (2026-12-12)

- Branch: `claude/project-thread-c2ka29`
- Stage commit: `d54f00b5aff458edbb9c9c406edda7d4ee949feb`
- Roadmap: `build/ci-main-stable` (in-progress, release 4.1.0)

## Changed paths

- `.github/workflows/ci.yml`
- `.github/workflows/aiverse-postmerge-full-validation.yml`
- `.github/scripts/setup-mac-runner.sh` (new)
- `docs/agents/build-monitor.md`
- `docs/devlog/systems.json`

## What and why

Measured on 2026-12-12: the last 40 CI runs on `main` were all cancelled; pushes land every 3-10
minutes while one run needs about two hours (14 jobs of roughly an hour plus queueing under the
public-repository concurrency cap). macOS jobs often waited the full 24 hours and were cancelled.
Details and rules: `docs/agents/build-monitor.md`, section "CI on main".

## Test evidence

- `actionlint` 1.7 on both workflows: no new findings (one pre-existing SC2010 warning in the iOS
  Xcode selection step, unchanged).
- `bash -n` and `shellcheck -x` on `setup-mac-runner.sh`: clean apart from SC1091 (info, relative
  source path).
- NOT RUN: a real CI run with these changes; the self-hosted runner install (needs the owner's
  registration token on the Mac); ccache hit rates.

## Next step

1. Merge; the first `main` runs after it must reach the end (watch for completed, not cancelled).
2. Owner registers the runner (`RUNNER_TOKEN=... .github/scripts/setup-mac-runner.sh`) and sets the
   repository variable `AIVERSE_MAC_RUNNER=1`; then dispatch `ci.yml` on `main` and confirm both
   macOS jobs run on `aiverse-mac`.
3. Dispatch `ci.yml` with `repeat_tests=render_model_parallel_jobs` to reproduce the Windows
   0xc0000409 crash, then fix the race.
