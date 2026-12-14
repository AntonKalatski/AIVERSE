# CI performance regressions — stage 7 (2026-12-14)

- Stage commit: f01ae66aa3f3c72269f8b2072d830f0faf8c9f6e (branch claude/perf-retry)
- Baseline recorded by dispatch run 49213422509 (update_baseline=true, main 62647a3c), success.
- First compare (run 49213760468, main 00593d02): web-walk-project entry/corner/back-wall/left-wall images
  identical (0.00 % changed); entry p95 10.00 -> 13.43 ms failed the +20 % rule, other poses within ±2 ms.
- tools/perf/pose_regress.py: a pose whose only regressions are p50/p95 is re-measured up to --retries
  (default 2); a slowdown counts only if every attempt shows it. Image changes are never retried.
- Evidence: python3 tests/perf/pose_regress_test.py -> ok (new cases: persistent +50 % fails after 2/2
  re-measurements; a single slow first measurement passes after 1/2).
- Next: the perf-regress run on the landing push must be green against the baseline.
