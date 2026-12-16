# Balance Lab 5.1 • experiments and campaign forecasts

Implementation 31c746fb09b9fe9b25b7d13740b4164fec41bb79 on feature/aiv20261216_tuning after the bb9477977d plan. See docs/features/difficulty-telemetry.json and docs/features/difficulty-campaign-forecast.json for the full file inventory.

- engine/meta/DifficultyExperiment.h routes trusted host keys using Meta and counts first outcomes. Tests in tests/meta/tests.cpp. No automatic production data ingest or deployment. The game host owns deduplication, reporting windows and authoritative settings.
- apps/editor/core/BalanceCurveOps.h and BalanceProfileOps.h in the same folder expose versioned transitions, ranked exclusions and read-only reports. apps/studio-native/StudioTools.h and tools/mcp/audit_registry.py share the registered operations. Tests in tests/difficulty_curve_mcp.py.
- tools/balance/studio_curve.py validates persisted forecast options and passes the existing fit to tools/balance/study.py. tools/balance/test_curve.py exercises Wilson diagnostics, mass conservation, retry costs and malformed input. No attempt to model learning or prove a causal winner.
- docs/application-packages.md and skills/verification/aiverse-balance-lab/SKILL.md document the host and editor workflow. Example counts in examples/libraries/app/difficulty-study.json. Studio evidence and UI paths in docs/handoff/studio-html5/difficulty-study.md.

On macOS arm64 rebuilt the changed Workspace unit and StudioSession against the existing branch cache and built the standalone aiverse_meta_tests target. CTest passed 1/1. Clean revision evidence in docs/evidence/detail-curve-study.json and docs/evidence/detail-curve-study.log.txt covers Meta, 13 Python difficulty tests, MCP including both rollback paths and mirrored trials, PULSE Python and native checks, catalogs, layers and the site check (293 entries, no errors). Short mirrored fixture timeouts are game outcomes. The full fixture ran separately in tests/detail_curve_checks.py.

Next resolve shared readiness checks and run merged-tree macOS quick validation before squash. No main integration, release or production rollout. Keep both roadmap items in progress.
