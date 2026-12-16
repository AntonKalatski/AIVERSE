# Hero progression in 5.0 calibration

Plan 6f1dfe1eb9d388045fe1a8faca226f8c1b13dd30 on feature/aiv20261216_tuning.
Updated docs/features/difficulty-profiles.json, docs/release-5.0-plan.md,
docs/devlog/systems.json and docs/devlog/live/site.json. The feed generated
21 files. No product tests for this plan. Fetched main at 1bd874ccf6.
The new main uses aiPlayerRules for per-slot data. Check both header sets
before integration. Next use GameCore::addHeroXp on disposable simulations
and persist the level alongside the corresponding measured cohort.
