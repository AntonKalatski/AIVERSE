# Matched hero progression in Balance 5.0

Branch feature/aiv20261216_tuning at 9d0524baa03dd4f0df6b3eb89c0ad9e13a358d48.
Plan and scope in docs/agent-handoffs/difficulty-hero-plan.md.

- apps/editor/core/BalanceOps.cpp applies XP in each disposable setup and
  reads effective stats through GameCore. Profile seat, ownership and level
  move together. No live project or game state is edited. This is setup and
  inspection, using the existing stat and progression implementations.
- tools/balance/curve.py validates optional heroLevel on measured profiles
  and cohorts. See examples/libraries/app/difficulty-profiles.json,
  docs/application-packages.md and skills/verification/aiverse-balance-lab/SKILL.md.
- Studio changes are in apps/studio-web/src/panels/DifficultyProfiles.tsx,
  DifficultyPanel.tsx, DifficultyPanel.css and difficulty.ts. See the capture
  and procedure in docs/handoff/studio-html5/difficulty-heroes.md.
- Tests in tests/difficulty_curve_mcp.py, tools/balance/test_curve.py and
  apps/studio-web/tests/difficulty.test.mjs. See docs/evidence/detail-curve-heroes.json
  and its companion log for the clean revision result. An equal-level pair drew
  twice. Level 3 won both legs against level 1 in the symmetric fixture.
  The original state was checked again after the trial. Actual results vary by game.

Mac verification relinked aiversemcp and the StudioSession driver with the new
BalanceOps object on the existing compatible branch cache. A separate syntax
check compiled the object source against the engine headers of origin/main
at 1bd874ccf6 and the branch's BehaviorAdaptive.h. The initial incomplete header
overlay failed to resolve relative includes, and stock headers alone lacked
the new policy. The complete header set plus the branch change passed.
The main API uses aiPlayerRules. After syncing the newer engine remove the
compatibility arm for the pre-migration GameCore slot accessor.
Next run a combined-tree build and the Mac quick suite before integration.
The branch still awaits main squash and site publication.

The regenerated roadmap feed also belongs to the two PULSE manifests.
Refreshed their evidence with the unchanged native PULSE executables, Python
and Studio suites, the rebuilt MCP pipeline and the site validator.
See docs/evidence/detail-curve-hero-pulse.json. No PULSE code changes.
