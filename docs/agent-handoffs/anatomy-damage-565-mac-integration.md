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

## CTest benchmark scheduling, 2026-12-16

Commit `7a0c97c274f033997f305ba25928dcf99c6f70c9` on
`feature/aiv565_integration` marks library_anatomy_damage RUN_SERIAL
in CMakeLists.txt and tests/libraries/CMakeLists.txt. The
[Windows run](https://github.com/chromealex/AIVERSE/actions/runs/49755269159/job/153276405442)
measured 2.9804 ms under CTest -j4. The test now runs without other tests
from the same CTest invocation. External workloads can still affect it.
The 2 ms limit, number of iterations, checksum, assertions, API,
runtime and save formats are unchanged.

Configured tests/libraries for AppleClang arm64 Release. CTest JSON
confirmed RUN_SERIAL. Before the commit, ctest -V -R '^library_anatomy_damage$'
--repeat until-fail:5 -j4 passed with medians of 1.75638, 0.991583,
1.98775, 1.24638 and 1.02658 ms. On the clean source commit the Release
rerun passed at 1.04888 ms with the same checksum 2310924867478234056.
Reconfigured the Debug sanitizer tree. Three tests passed with ASan
and UBSan. See docs/evidence/anatomy-damage-565-serial.json and its log.
The earlier sanitizer report remains available for the pre-scheduling tree.

Pending a fresh Windows measurement, full Mac quick and publication.
The four other Windows failures also occur on main and are tracked in
[#622](https://github.com/chromealex/AIVERSE/pull/622). The intermittent
Linux recovery failure is tracked in
[#620](https://github.com/chromealex/AIVERSE/pull/620). Neither fix is
included here. Next, check the isolated timing in CI.

### Main sync, 2026-12-16

Commit 38f5db41af56239fdbf3e56bfe2a04cd69e8e2e3 brings main cec3f65ba5 into
9980c7a80c41c98ecf81cd06b98c9377c3a26512. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

On 9980c7a80c, the hosted Windows run still measured 2.6508 ms above the 2 ms limit with serial execution. The checksum remained 2310924867478234056. No benchmark or threshold change. PULSE and Windows fixtures remain separate in #620 and #622.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### Integration with main e281cf2f4e, 2026-12-17

ae036eba0987903992d46d5dabd4e0d867770b7a incorporates e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. Kept both appended sections of docs/ecs-mechanic-composition.md verbatim, preserving the LIQUA and Lua notes. Regenerated the feed. Site validation passed for 310 entries, the catalog validated 342 skills and 26 intents, layer checks passed with no inversions, partial audit passed. Strict audit reports ten diagnostics including platform and publication work. This sync has no new runtime, sanitizer, device or publication result. Complete the outstanding verification and combined Mac quick before squash.
