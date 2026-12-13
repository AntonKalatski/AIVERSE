# Stage 5s — fail-closed integrated acceptance gate

2026-12-05; branch `feature/studio-preview-sessions`; parent `23c7854bf2d4545dcea8af42b6f3b48b02cffcd8`. Requested starting commit 9b0c03fe was already superseded by Stage 5r on the branch.

## Changes
- `tools/studio/preview_acceptance.py`: require exactly one executed, passing JUnit case for each of 16 Preview/InputFlow CTest contracts.
- `tools/studio/test_preview_acceptance.py`: regression fixtures for complete, missing, duplicate, failed, skipped and invalid reports.
- `tools/studio/verify_mac.sh`: Node/Python prerequisites, skill catalog check, remove stale JUnit output, run strict gate after existing single CTest invocation.
- `tools/studio/verify_headless.sh`: include portable generation/watchdog executable.
- `docs/studio-preview-sessions.md`: manual matching-bundle acceptance matrix.
- `docs/features/studio-preview-sessions.json`: evidence and coverage; feature is not marked ready.

## Verification
- Actual direct git ls-remote: exit 128 (Could not resolve host: github.com). GitHub API used for repository access.
- Actual isolated Python unittest: PASS 6/6 on candidate gate/test source.
- Actual CTest synthetic inventory: 16 passing dummy commands -> CTest exit 0, gate exit 0; one deliberately skipped GPU dummy command -> CTest exit 0, gate exit 1. This verifies report semantics, not GPU or engine execution.
- Candidate Git blob identities: gate `896443b093b04d8181f73b20b81a968c28501fd7`, regression `652446a229343445e106a8e34bd75da66cec96fb`. Committed blob identity verification follows commit creation.
- Full Mac/React/native build, CTest engine tests, skill catalog execution, real Studio/Hospital devices, Metal and merged-tree quick gate: NOT RUN in this Linux environment.

## Remaining
Run the existing unified Mac entrypoint on BUILD_VOLUME. Resolve any build or mandatory test failures, then execute the documented manual acceptance matrix and merged-tree quick gate before merge. This stage changes QA only, not runtime input, SDK permissions or persisted schemas. No release or main merge.
