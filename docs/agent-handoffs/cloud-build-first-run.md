# Cloud build — first real run (2026-12-14)

- Branch `claude/project-thread-exj8fi`, restarted from main after PR 508; commits f1b8ccf1 (elapsed seconds for
  running jobs), 746d1430 (per-platform notes, failed step, real recorded run in the Studio demo), then devlog,
  evidence and manifest commits.
- Runs of `.github/workflows/cloud-build-selftest.yml` (skirmish template, standard GitHub-hosted runners, no cache):
  - 49270284433 `all`: linux 20 min, android 19, web 18, macOS .app 76 — success; windows failed (engine bug);
    iOS cancelled to free the queue for the Windows fix.
  - 49274550517 `windows` with the fix: success, 20 min.
  - 49289009925 `ios`: success, ~116 min (Simulator app + Xcode project, no signing secrets).
- Engine bug found: MSVC skips dropped Metal text (`#if !AIVERSE_MSL_SOURCE_KEPT`) without lexing raw strings;
  `#if` glued after `R"(` in engine/view/game/GameTerrainShaders.h left an unbalanced `#endif`. Fixed + check
  tests/build/build-size/msl_skipped_directives.py, landed in main 39d4df6b (PR 582) before the v4.1.0 tag.
- Tests: `python3 tools/cloudbuild/test_cloud_build.py` 17/17 (docs/evidence/cloud-build-tool-tests-2.json),
  Studio cloudBuild tests (cloud-build-studio-logic-2), `bash tests/build/build-size/run.sh`
  (cloud-build-msvc-guard), Studio web `npm run test:shell` 100/100, `npx tsc --noEmit`, site `check` 0 errors.
- Not verified: signing with real secrets (Android keystore, Apple, Windows), artifact download from this container
  (GitHub artifact storage host blocked by the container network), native Studio on macOS/Windows.
- Next: land the branch into main as one squash once the v4.1.0 freeze is lifted; then devlog/site publish check.
