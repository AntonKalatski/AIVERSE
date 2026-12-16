# PR #565 · macOS integration · 2026-12-16

Branch `feature/aiv565_integration` merged main `affc2c4b13399ef2a48d1397e686e646b932b2d8`
into the contributor's `bdefcf0f84` at `3d832eea81e9c74c663ae76580073de56bad3382`.
The nine root README files now reflect 341 skills and 166 library packages.
`engine/compute/ComputeTwinCatalog.h` retains both the speech entry and all seven
Schism entries. `docs/devlog/systems.json` targets 5.0.0 since 4.2.0 has shipped.
Regenerated `docs/devlog/live/site.json`. This merge adds no new API or save
format changes to the proposed branch. SHATTER remains the destruction owner
under `docs/agents/destruction.md`.

Built `tests/libraries` with AppleClang, Debug, -O1, ASan and UBSan enabled with
recovery disabled. Built targets aiverse_mesh_fracture_tests,
aiverse_anatomy_damage_tests and aiverse_anatomy_example.
`./run-tests.sh --no-build --build-dir "$BUILD_ROOT/aiv565-review/check" --filter "^library_(mesh_fracture|anatomy_damage|anatomy_example)$"`
passed 3/3 on the combined tree. The committed rerun also passed 3/3.
See `docs/evidence/anatomy-damage-565-mac-sanitizers.json` and its log.
Summary and logs remain under the external build tree's test-reports.

Also passed with Python 3 on the combined tree:
`tools/compute/check_twin_catalog.py` (211), `tools/readme/check.py` (9),
`tools/layers/check_layers.py`, `tools/site/build.py check` (293),
`tools/skills/catalog.py check` (341), `tools/libraries/catalog.py check` (166),
`tools/skills/audit.py --strict`, `tests/skills/catalog_test.py`,
`tools/agents/check_feature.py docs/features/anatomy-damage.json` and
`tools/agents/audit_compliance.py --base origin/main --allow-partial`.

CI for the refreshed branch is pending. The previous run predates this merge.
NOT RUN here: full merged-tree Mac quick gate, native demo, GPU checks,
Windows, Linux, Android and web. The shared build volume lacks room for a
second full Debug tree. Recheck CI and evidence freshness after the merge,
then run the full gate and complete capture and web demo work before integration.
