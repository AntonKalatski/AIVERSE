# Handoff: performance regressions in CI, Stage 1 (2026-12-12)

- Feature: `ci-perf-regress` (roadmap `build/ci-perf-regress`, target 4.1.0), requires `walk-regression-poses`
- Branch: `claude/perf-regress-1797111448`, stage commit `8e901240ef19e2cec85b52372ab0b1608945e207`
- Changed paths: see `docs/features/ci-perf-regress.json` (changed_paths)

## What

- `tools/perf/pose_regress.py`: for each recipe under examples/ and demos/ with `walk.poses` (or `--scene`),
  runs `aiverse_renderbench --scene --walk --start <pose> --capture --capture-frames 120 --freeze-time 0.5
  --output`, then compares with `--baseline`: PSNR / changed pixels (worst channel > 8) and
  `walk.framePacing` p50 / p95. Fails on capture errors, PSNR < 40 dB or > 0.5 % changed pixels,
  p50 > +10 % or p95 > +20 % (and > 1 ms). No baseline: report only. `--update-baseline` replaces it
  explicitly (refused when a pose failed). summary.json + GitHub step summary table.
- `.github/workflows/perf-regress.yml`: push to main (and dispatch with `update_baseline`) on
  `[self-hosted, macOS, ARM64, aiverse-mac]`, only with `AIVERSE_MAC_RUNNER=1`. Release arm64 renderbench
  in build/perf (kept between runs), baseline in `$RUNNER_WORKSPACE/perf-baseline`, artifact pose-regress.
- `.github/actionlint.yaml` declares the custom runner label.

## Evidence

- `python3 tests/perf/pose_regress_test.py`: ok (fake renderbench: no implicit baseline, explicit update,
  identical pass, half the pixels changed fails, p95 +6 % passes, p95 +50 % fails).
- actionlint on perf-regress.yml: clean. `tools/site/build.py check`: 0 errors.
- NOT RUN: native renderbench on the Mac (first run after merge has no baseline; then dispatch
  `update_baseline`). Native `--capture` writing PPM is taken from docs/renderbench-walk-web.md.

## Next step

After merge: watch the first push run on aiverse-mac, dispatch with update_baseline once it is green,
then confirm a following push compares against it. Only examples/web-walk-project has poses today;
add `walk.poses` to the issue-fix recipes to widen coverage.
