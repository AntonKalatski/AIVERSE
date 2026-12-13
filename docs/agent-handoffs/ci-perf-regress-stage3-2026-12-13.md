# CI perf regressions — stage 3 (2026-12-13)

- Stage commit: bdfd5897617c2fbe15c05c909b96d5e94d9ba814 (branch claude/perf-regress-log-1797140530)
- Cause: perf-regress run 49067085798 (main 2db23177) built aiverse_renderbench on aiverse-mac, but all
  four web-walk-project poses failed "no report; no capture" with renderbench exit 0. --out perf-current
  was relative and renderbench runs with cwd = the recipe folder, so it wrote outside perf-current.
- Change: tools/perf/pose_regress.py resolves --out and --baseline; on a failed pose it prints the last
  15 renderbench log lines into the job log (artifacts cannot be fetched from the cloud agent).
- Evidence: tests/perf/pose_regress_test.py now passes relative --out/--baseline: old tool fails
  ("FAILED ... no report; no capture"), new tool "pose_regress_test: ok".
- Next: next main perf-regress run should capture; then dispatch with update_baseline=true.
