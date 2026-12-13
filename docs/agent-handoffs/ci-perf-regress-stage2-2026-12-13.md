# Handoff: performance regressions in CI, Stage 2 (2026-12-13)

- Branch: `claude/perf-regress-fix-1797121891`, stage commit `c0d6148c327ba5b05143e5257e1e369860f334c9`
- Changed paths: `tools/perf/pose_regress.py`, `tests/perf/pose_regress_test.py`, `docs/features/ci-perf-regress.json`

## Failure

First perf-regress runs on aiverse-mac (fc3ce176, 64585733): renderbench built, then
`FileNotFoundError: 'build/perf/aiverse_renderbench'`: the relative binary path was used after
`cwd=<recipe folder>`.

## Fix and evidence

The tool resolves `--renderbench` to an absolute path. The test now passes a relative path:
with the old tool it fails with the same FileNotFoundError, with the fix `pose_regress_test: ok`.

## Next step

Merge, watch the next perf-regress run on aiverse-mac, then dispatch with update_baseline.
