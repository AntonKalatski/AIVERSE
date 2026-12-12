# Handoff: stable CI on main, Stage 2 (2026-12-12)

- Branch: `claude/ci-stable-179708964828305`
- Stage commit: `50cae10e7b8a1a37bbeaef92c3031bb5157a8619`
- Changed paths: `.github/workflows/ci.yml`, `.github/workflows/ci-cancel-closed.yml` (new), `docs/agents/build-monitor.md`

## Finding

Two and a half hours after Stage 1 (squash 12e407ce) the CI run on main (7e175378) still had all 13
jobs queued. The runner pool was held by 46 unfinished `pull_request` runs; only one belonged to an
open PR. The rest were runs of merged or superseded PRs, which concurrency never cancels because
each PR number is its own group.

## Change

- PR concurrency groups by `github.head_ref`, so a new PR from the same branch cancels the old runs.
- `ci-cancel-closed.yml` (`pull_request_target`, closed) cancels unfinished runs for the PR head.

## Evidence

- actionlint: no new findings. NOT RUN: a real close event.

## Next step

Owner decision on cancelling the 45 stale runs now (blocked for the agent) and on a lighter PR matrix.
