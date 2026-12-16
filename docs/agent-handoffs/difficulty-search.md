# Measured parameter search, player strength and heatmap

Implementation e3a1b3373e912e364e6442ff9ff8a574b4cbce45 on feature/aiv20261216_tuning.
Planning in docs/agent-handoffs/difficulty-search-plan.md. The 5.1 rows in
docs/devlog/systems.json cover telemetry and campaign forecasting only.

The Workspace operations in apps/editor/core/BalanceProfileOps.h and
BalanceCurveOps.h validate the grid, resolve the chosen values, persist
settings and reject incomplete or misordered tables. BalanceOps.cpp applies
the choices in copies. The existing director in
libraries/include/aiverselib/BehaviorAdaptive.h consumes a bounded strength
estimate. Per-game owners supply the underlying scores. No production
inventory, ratings or player records are inferred from the test profiles.
The game must consume the reviewed settings at an authorized boundary.
tools/balance/curve.py compares primary outcomes and labels sensitivity with
held-constant variants. The design and thresholds are documented in
docs/application-packages.md and skills/verification/aiverse-balance-lab/SKILL.md.

See docs/handoff/studio-html5/difficulty-search.md and
docs/features/difficulty-profiles.json for captures and paths. The original
test fixtures are in tests/difficulty_curve_mcp.py, tools/balance/test_curve.py,
tests/libraries/behavior_adaptive_tests.cpp and
apps/studio-web/tests/difficulty.test.mjs. The panel example at
examples/libraries/app/difficulty-search.json is illustrative. Submit through
Studio or Workspace. Direct curve.py CLI input excludes native tuning metadata.

Mac verification relinked the changed Workspace code with the existing branch
cache, recompiled the policy tests, and exercised native StudioSession dispatch.
A syntax-only check also passed with the newer main headers at 1bd874ccf6
and our branch policy header. See docs/evidence/detail-curve-search.json and
the corresponding log for the clean revision. PULSE was rechecked because
its manifests reference the regenerated feed. No PULSE logic changed.

Next combine with the newer engine changes and run the merged-tree Mac quick
suite before integration. Keep the 5.0 row in progress until then. Check
the global feature policy and publish the site with the eventual main squash.
