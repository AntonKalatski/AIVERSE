# Server study • 5.1

Implementation 635d2780a188ac40d76466e74fbfe65178a7057b on feature/aiv20261216_tuning after 34adadcdf5. Full scope in docs/features/difficulty-telemetry.json.

- engine/meta/DifficultyExperiment.h and tests/meta/{CMakeLists.txt,tests.cpp,difficulty_report.cpp} cover a trusted server window per deployed plan. The fixture creates synthetic first attempts, no external service.
- apps/editor/core/BalanceCurveOps.h checks version and chooses the saved game, plan and experiment. tools/balance/studio_curve.py and tools/balance/study.py accept only a bounded operator-selected report. Tests in tests/difficulty_curve_mcp.py and tools/balance/test_curve.py.
- See docs/application-packages.md and skills/verification/aiverse-balance-lab/SKILL.md for the server contract. The game host owns outcome deduplication, clock, window boundaries and atomic publication to trusted storage. No deployment, transfers or live player data. Report age limited to 24 hours with 60 seconds forward clock skew. Plan checksum detects mismatch and assumes trusted input.
- See docs/handoff/studio-html5/difficulty-report.md for apps/studio-web/src/panels/DifficultyStudy.tsx and browser checks.

macOS arm64 verification rebuilt the affected Workspace unit and relinked the native session using the existing branch cache. Standalone Release builds of aiverse_meta_tests and aiverse_difficulty_report_fixture passed, CTest 1/1. BalanceOps.cpp syntax passed against the newer 1bd874ccf6 headers with the branch policy header. Clean revision evidence in docs/evidence/detail-curve-server.json and docs/evidence/detail-curve-server.log.txt includes 400 synthetic players, repeated reads, stale and cross-project rejection, 14 difficulty tests, PULSE, integration surfaces, layers, catalog and site.

Next resolve shared readiness errors and run the merged-tree Mac quick gate before squash. See docs/agent-handoffs/difficulty-report-plan.md for the main baseline. No release gate waiver.
