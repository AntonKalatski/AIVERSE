# Stage 5t — hosted non-GPU native contract coverage

2026-12-05; branch `feature/studio-preview-sessions`; parent `c75824d78074fee8df35c4d369be7a0d721652f0`.

## Changes
- `.github/workflows/studio-html5-web.yml`: include Preview Sessions branch in push triggers; macOS job builds 13 native test targets and executes all 15 non-GPU Preview/InputFlow cases (including Node and Python source contracts); verifies JUnit, checks skill catalog and uploads report.
- `tools/studio/preview_acceptance.py`: explicit CI-only mode, excluding only the GPU case, retaining strict default.
- `tools/studio/test_preview_acceptance.py`: regression proves CI-only cannot waive a missing non-GPU case or convert strict missing GPU into PASS.
- `docs/studio-preview-sessions.md`, `docs/features/studio-preview-sessions.json`: scope and evidence updated; not ready.

## Actual verification
- Linux container, Node 22.16.0, CTest 3.31.6. Direct git ls-remote exit 128 (DNS); GitHub API available.
- Stage 5s gate and fixture reconstructed from fetched sources, git hash-object matches committed blobs 2/2. Actual Python 6/6 PASS. Synthetic CTest 16 passing commands -> gate exit 0; one SKIP_RETURN_CODE 77 dummy GPU command -> CTest exit 0, strict gate exit 1.
- Stage 5t candidate actual Python 7/7 PASS. Reused actual synthetic JUnit: strict full gate exit 0; CI-only gate with skipped dummy GPU exit 0 (15/15); default strict with skipped dummy GPU exit 1. Candidate gate blob a624c5b74e4c100bab77b6a5a1276c922ea3433b; fixture blob 2d7d3246e43628dad89c023775976a9e546c34ef.
- All 15 CTest names and 13 build targets checked against fetched native CMake declarations. This is static validation, not a CMake configure or hosted build.
- Hosted workflow run, full Studio build, real CTest engine tests, skill catalog runtime, actual GPU/device/Hospital acceptance NOT RUN locally. No GPU waiver in workstation runner, no main merge.

## Remaining
Review hosted macOS and frontend CI outcomes. Fix actual integration failures. Run `bash tools/studio/verify_mac.sh` on BUILD_VOLUME, then manual Stage 5s matrix and merged-tree Mac quick gate. Hosted contracts cannot prove GPU or manual device acceptance.
