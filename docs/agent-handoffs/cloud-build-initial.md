# cloud-build — initial handoff

Owner: build. Roadmap: build/cloud-build (target 4.2.0, in main 419d4eb7).
Plan: Claude doc "Облачная сборка из Studio — план (4.2.0)", stages C0-C6.
Decision (user 2026-12-12): no AIVERSE servers; builds run on GitHub Actions in the game developer's own
repository (their minutes) or their own runners.
Architecture: reusable `.github/workflows/game-build.yml` (workflow_call) + stub
`platform/cloud-build/aiverse-build.yml` copied into the game repo; editor tool `tools/cloudbuild/cloud_build.py`
over `gh` + `git`; editor core ops cloud_build_* (next); Studio Build panel card (next).
Next: stage C1 commit + self-test run on the PR.

## Landing (2026-12-12)

- Branch tip before landing: 16be4b31 (evidence) + devlog entry commit; squashed into main as one commit (PR 508).
- Checks on the branch: `python3 tools/compute/check_twin_catalog.py` OK, `python3 tools/numeric/check_numeric_mode.py` OK,
  `python3 tools/site/build.py check` 0 errors, evidence in docs/evidence/cloud-build-*.
- Roadmap item build/cloud-build stays `in-progress` until a real cloud run passes.
- Next: wait for the `cloud-build-selftest` run (queued in the shared CI), record real cloud_build_status/runs into
  apps/studio-web/src/mockCloudBuild.json and capture a run screenshot; verify signing secrets on a test repository;
  Mac quick gate on main (cloud_build test + aiverse_editor_core build).
