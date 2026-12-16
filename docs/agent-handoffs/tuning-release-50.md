# Difficulty release assignment · 2026-12-16

Branch fix/tuning-release-50, correction 1f8f6fe45d3d416f82b35429a25addab4a86a2a3, synchronized at 7155bd073b5011f9ebda09a12e57fe3e40dd73ab over main 482ab96959. The implementation shipped to main in 25a0faacfc. Its next release is 5.0.0. Adjusted docs/devlog/systems.json, generated docs/devlog/live/site.json, docs/release-5.0-plan.md and docs/application-packages.md. No code, API, saved data or delivery date changes.

Checked source and generated release lists against main. Only difficulty-telemetry and difficulty-campaign-forecast moved. Eight planned 5.1 items and the separate SIMD work retained their targets. Python 3.12 site check passed for 298 entries. All ten tests/site_web_demos.py cases passed. Roadmap validation and audit_compliance.py --base origin/main reported zero errors. No feature manifests changed.

Mac gate blocked. Two ./run-tests.sh --quick --no-build runs on the original documentation correction encountered timeouts in skill_library_isolation and sun_vsm_renderer_casters_metal, then nav_sparse_hierarchy, liqua_cpu and sun_vsm_renderer_casters_metal plus animation_video_mocap_ops (two captured frames) and aiverse_tests (grid_fields_perf_256 over budget). After main changed, the rebuild at 9b04984d6e284583e7869d9e7add00b8299fab0c stalled at 99 percent under heavy disk contention. Stopped that obsolete job after two further main commits. No tests or timeouts changed. No green quick run on the latest combined tree. Next run the Mac gate when resources are available before squashing and checking Site. No publication of this metadata correction.

## Superseding integration decision · 2026-12-16

Base d43151bdffd221e29178d9a7059c2a99e1f1d7a2, tested candidate 90c9edf40f7e6b191b297169c570f56188e00d3b. The user requested focused verification for this documentation correction and adoption of the rule. Mac quick NOT RUN on this candidate by that one-time direction. Earlier failures remain recorded above. Future edits to gate rules themselves require Mac quick.

AGENTS.md and the workflow and feature contracts link to docs/agents/contracts/build-testing.md. The only existing roadmap entries reassigned were difficulty-telemetry and difficulty-campaign-forecast, both verified at 5.0.0 in the source and regenerated feed. Added the build workflow record. No runtime or CI changes.

git diff --check origin/main HEAD and tools/agents/check_contracts.py passed. Python 3.12 tools/site/build.py check validated 310 entries. tests/site_web_demos.py passed 10 tests and skipped one requiring a built mobile sky demo. See docs/evidence/docs-only-main-gate.json for commands. Next verify readiness and strict coverage on the squash, then confirm Site publication.
