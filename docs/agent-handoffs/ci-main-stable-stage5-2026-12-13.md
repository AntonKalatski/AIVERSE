# CI on main stable — stage 5 (2026-12-13)

- Stage commit: dff2a51f0a973766b4b3f81ace120ba48644086c
- Paths: .github/workflows/ci-cancel-closed.yml and 11 pull_request workflows without a concurrency
  group (cloud-build-selftest, gamecore-progression-module, spectrafx-arm64-functional-repro, web-*
  contract/comparison/storage checks, windows-gl-enum-contract).
- Why: at 03:35 UTC main CI run 49049240714 (f01af85e) had been queued 2.5 h; ~60 unfinished PR runs
  of these side workflows (several per branch, one per push) held the hosted runners.
- Change: group `${{ github.workflow }}-${{ github.head_ref || github.ref }}`, cancel in progress on
  pull_request. ci-cancel-closed also cancels runs of earlier pushes to the closed PR's head branch
  (same head repo), and does nothing while another open PR uses that branch.
- Evidence: actionlint and yaml parse clean on all changed workflows. Runtime effect to be seen on the
  next PR pushes; no tests apply.
- Next: watch main CI 49049240714 / later run reach completion; Android crash lines; perf baseline.
