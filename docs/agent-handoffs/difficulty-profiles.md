# Difficulty templates and checkpoints for 5.0

Branch feature/aiv20261216_tuning at b3eda33c7d0c66c614a43f51333ef4b5ce3e814d.
The design checkpoint is in docs/agent-handoffs/difficulty-profiles-plan.md.
The implementation files are enumerated by docs/features/difficulty-profiles.json.

- libraries/include/aiverselib/BehaviorAdaptive.h adds the checkpoint policy
  over the existing director. It consumes project observations and returns intents.
  The project owns rating, player power, score aggregation, authorized actions,
  state persistence and integration into the game.
- apps/editor/core/BalanceProfileOps.h, BalanceCurveOps.h and BalanceOps.cpp
  expose the catalog, evaluation, paired trials and project save through
  Workspace. apps/studio-native/StudioTools.h and tools/mcp/audit_registry.py
  register the read-only tools. Trial calls use the built-in GameCore bots.
- tools/balance/curve.py fits a shared plan across ordered cohorts.
  tools/balance/studio_curve.py also accepts targets with empty measurements.
  See docs/application-packages.md, skills/verification/aiverse-balance-lab/SKILL.md
  and examples/libraries/app/difficulty-profiles.json.
- apps/studio-web/src/panels/DifficultyProfiles.tsx and DifficultyPanel.tsx
  share the draft with difficulty.ts. See docs/handoff/studio-html5/difficulty-profiles.md.

## Evidence and limits

See docs/evidence/detail-curve-profiles.json and the matching log for the
commands, tested tree and focused Mac results. BUILD_ROOT selects the isolated
build outputs. AIVERSE_TEST_POLICY, AIVERSE_TEST_RECORDER and AIVERSE_TEST_MCP
identify the test executables. The Mac check recompiled the modified Workspace
object and linked against a compatible cache. The Studio bridge used a focused
StudioSession driver. The test corpus includes tests/difficulty_curve_mcp.py,
tests/libraries/behavior_adaptive_tests.cpp, tools/balance/test_curve.py and
apps/studio-web/tests/difficulty.test.mjs. A single seed is a smoke test.
The average player on seed 7 won on the first start and lost on the second
for easy, normal and hard. The panel test with the expert on seed 1 yielded
the same rates. Neither is evidence for tuning a released game.

The 900-second fixture mode took longer under load than the 90-second
CTest limit. Next separate the smoke test from the long verification.
Then integrate the newer ECS changes from main on a provisioned build volume,
run the merged-tree Mac quick suite and recheck feature policy before a squash.
The local volume had under 3 GiB free during initial builds. No release, site publication or main
integration has taken place. Keep the roadmap entry in progress.
