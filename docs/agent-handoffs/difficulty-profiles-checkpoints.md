# Difficulty trial verification time budget

Branch feature/aiv20261216_tuning at be010e97683250ed90e872bf7dfe9c22fd4f1e8a.
This follow-up changes only tests/difficulty_curve_mcp.py and
tests/detail_curve_checks.py. No product or schema change.

The ordinary CTest invocation checks six one-second legs in the disposable
Skirmish fixture, including profile assignment, identical map/rules revision
and timeout handling. For full mirrored matches, pass --full after the engine
argument. The extended suite does this automatically with 900 game seconds
allowed per leg. Both paths retain the policy, example, version and history
checks. See docs/evidence/detail-curve-checkpoints.json and the matching log
for the exact command and successful runs. The earlier product build, web
suite, captures and catalog checks are in difficulty-profiles.md and
docs/handoff/studio-html5/difficulty-profiles.md.

Next run the full Mac quick validation on the combined tree with current
main before integration, then update the site on squash.
