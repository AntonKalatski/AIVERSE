# AIVERSE 5.0 engine layers

## 2026-12-15 · build / engine-layers-clean

Branch `feature/aiv20261215_layers5` from `545f42b40731f2a9ccc3a00dd937facccb9950b7`.
The release line is still 4.2.0. Hold this work for 5.0.
Scope and exact paths are in `docs/features/engine-layers-5.json`.
Keep the existing audio and localization interfaces. Move the sound contract below
the Lua binding and isolate source extraction from game rules. Make layer updates
refuse new dependencies before writing either list. No tier changes, save or API breaks.
Baseline `python3 tools/layers/check_layers.py` passed with 72 listed inversions.
Acceptance requires two fewer exceptions, negative update tests, native localization
and Lua speech checks. Implementation tests NOT RUN at planning time.

Plan commit `ff9512604714d51666903f4f0abba3b8cefcec2e` updates the manifest,
this record, docs/agents/feature-policy.json, docs/devlog/systems.json and
docs/devlog/live/site.json. Both `python3 tools/site/build.py feed` and
`python3 tools/site/build.py check` passed (287 entries, zero errors).
CI NOT RUN. Next implement the two extractions and guard in the listed files.

## 2026-12-15 · first two host dependencies

Branch `feature/aiv20261215_layers5`, implementation and tested SHA
`a3c18320f2e7462510a3baa786366eee91dabeab`. The roadmap stays in progress.
Exact paths are in `docs/features/engine-layers-5.json`.

- `engine/audio/ScriptSound.h` owns the pure sound contract used by AudioScriptSound.
  The Lua registration declaration stays in `engine/view/game/ScriptSound.h`.
  Code relying on its transitive inclusion via AudioScriptSound must include the
  view header explicitly, as in `tests/speech/speech_lua_test.cpp`.
- `engine/i18n/SourceStrings.{h,cpp}` owns mapStem and collectSourceStrings.
  `engine/game/Localize.{h,cpp}` retains the typed rules adapter. The CLI and
  ProjectLocalization read the same JSON keys and do not need GameData.
  CMake keeps the aiverse_i18n target for existing consumers. Manual static
  archive links must include aiverse_i18n_tables too. No save or Lua API changes.
  GPU-TWIN: exempt — infrequent project JSON and string processing.
- `tools/layers/check_layers.py --update` validates before writing either list.
  Only two T1 entries were removed from `tools/layers/engine_tiers.json`.
  No tier assignments changed. See `docs/architecture-layers.md`.

Mac Debug, AppleClang, Unix Makefiles, portable paths. D is the external task
build root and B its mac configuration. The first generation overlapped edits
to CMakeLists.txt. Interrupted that stale build, regenerated using
`cmake -S . -B "$B" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug -DAIVERSE_DEBUG_INFO=lines -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_TOOLS=ON -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_STUDIO_HTML5=OFF -DAIVERSE_FETCH_TEMPLATES=OFF -DAIVERSE_PORTABLE_PATHS=ON`.
Built with `cmake --build "$B" --parallel 6 --target aiverse_i18n_text_tests aiverse_i18n_tool aiverse_speech_lua_tests`.
`cmake --build "$B" --target aiverse_i18n/fast --parallel 6` compiled and archived
the game adapter only. No compiler warnings in the focused logs.

On the clean code commit, `python3 tools/agents/evidence.py` recorded the commands in
`docs/evidence/engine-layers-5-mac.json` and results in `docs/evidence/engine-layers-5-mac.log.txt`.
`./run-tests.sh --no-build --build-dir "$B" --filter "^(engine_layers|i18n_text|speech_lua)$"`
passed 3/3. Summary retained under `$B/test-reports/20261215-142221-66618/summary.txt`.
The Python layer suite also passed directly (9 tests), including refusal of new layer
and tier edges while resolving old ones. Speech Lua passed 7 checks. The CLI and text
test link only i18n_tables, engine and text among AIVERSE libraries. Engine table check
had 0 errors and 123 warnings (102 equal to English, 21 missing translations of three
net.markup keys across seven languages). Language files unchanged. Site check passed
with 287 entries. Layer, registry and ECS checks passed.

CI, full client, merged Mac quick gate and non-Mac targets NOT RUN. No 4.2 release
note or publication. Hold for the 5.0 line. Remaining inversions total 70
(29 T1, 40 T2, 1 T3). Next isolate the game audio adapter from the mixer after
reviewing its ECS debt and selection-voice coverage. Retest on the combined tree.

### Strict audit follow-up

On `1759ed563f`, `python3 tools/agents/check_feature.py docs/features/engine-layers-5.json --ready`
and `python3 tools/agents/audit_compliance.py --base origin/main --format json` failed with
202 repository roadmap errors. Compared the sorted errors with feature_policy.roadmap_report
on base 545f42b407 (all prior manifests unchanged). Identical lists, 200 done items with
pending checks and two duplicate mappings (inputflow/xr-ar, render/rt-shading-complete).
The individual manifest validator with ready and Git verification passed. Path coverage
matches the diff exactly. The partial audit passed. No policy or historical record
was relaxed. Resolve upstream registry inconsistencies before integration.

### 2026-12-15 · release baseline sync

On the same branch, `29af6861bf820e696b0da05a056e90b74601d7c8` incorporates
`5d29655ded9aa1a75eaf228b0662e85fbe1fb5b3`. Main now targets 5.0.0.
The release changes include CMakeLists.txt, docs/agents/feature-policy.json,
docs/devlog/systems.json and the generated feed. Resolved the site.json conflict
by rerunning `python3 tools/site/build.py feed`. No additional API or save changes.

Repeated the above CMake configuration, focused builds, adapter archive and filtered
runner with the updated version. 3/3 tests passed. Summary retained under `$B/test-reports/20261215-142955-87630/summary.txt`.
See the current report
`docs/evidence/engine-layers-5-sync-mac.json` and corresponding log. The previous
report describes the earlier CMake version only. The new base has one additional
pending manifest for engine-release-420. CI and the merged quick gate remain NOT RUN.
Keep the roadmap open for the remaining 70 inversions and resolve upstream
registry inconsistencies before requesting integration.

### 2026-12-15 · remaining inversions

Sync commit `969551ed569dcf577304859636dc4eb7c2565a48` on
`feature/aiv20261215_layers5` incorporates main through ECS E3.5
`b2f7fd0500`. Resolved the generated site.json via tools/site/build.py feed.
Site check passed (288 entries), check_layers.py passed with 70 outstanding.
Full tests NOT RUN at sync. No interface changes in the sync itself.

Next remove all 70 entries for build/engine-layers-clean. Extract shared value
types and protocols, keep NEREID contact parsing in the world library, and
relocate game-specific presentation glue, persistence and networking adapters
to their consuming layer. Keep algorithms, serialization and tier definitions
unchanged. Check paths, IDs and deterministic behavior on the combined tree.

### 2026-12-15 · zero tier inversions

Stage 3dcd5fde1215e3c29d29c451a6a7526b6a68e9a0 closes the last 70 entries.
See docs/features/engine-layers-5.json for the path list and docs/architecture-layers.md
for the new owners. The original 65 paths retired by this stage have no remaining
includes. No changes to tier order, state layout, wire formats or algorithms.
The locomotion implementation now links via aiverse_world. The new view keys
identify GPU requests, GI chunks, collider intervals, regions and entrances.

Mac checks on this stage: tools/layers/check_layers.py 0 edges / 0 debt,
tests/layers_subsystems_test.py 9 passed, ECS 364 existing hits with none new,
numeric mode 67 fixed representation and 1476 bridge uses, GPU catalog 200 entries,
registry 49 areas, catalog 339 skills. Built aiverse_world and aiverse_actor.
An initial standalone syntax probe used the wrong TriangleBvh suffix and omitted
the Box3D include directory. Correcting the command resolved both. The public
engine/net/buildings/BuildingRuntime.h umbrella exposes a pre-existing const
World read error in engine/buildings/BuildingActorLifecycleTick.h. Fix that
read and compile the umbrella in examples/world/runtime-building/main.cpp.
The combined PULSE quick suite is still pending. No platform or release sign-off.

### 2026-12-15 · native building umbrella and focused verification

d17d26b236ff2b9484d1572c7635ef2bcef33120 changes the const World lookup
in engine/buildings/BuildingActorLifecycleTick.h. The example in
examples/world/runtime-building/main.cpp now consumes the public umbrella
engine/net/buildings/BuildingRuntime.h. Both Clang syntax checks passed.
The locomotion evidence now points to tests/actor, and old manifests
whose historical path list was their only link to this change are untouched.

Mac Debug builds completed for aiverse_world, aiverse_actor, aiverse_game_audio,
aiverse_game_fx, aiverse_world_tests, aiverse_ecs_native_persistence_test,
aiverse_library_delta_tests, aiverse_library_voxel_tests, aiverse_speech_lua_tests,
aiverse_i18n_text_tests and aiverse_i18n_tool. The last two game adapters
were compiled as static archives via the Make fast targets.
docs/evidence/engine-layers-5-zero-mac.json records the 7/7 CTest run,
standalone memory and time probes, registry and site checks. Localization
reported 123 warnings, zero errors. Partial feature audit passed 14 manifests.
Next run the full merged quick suite and strict readiness checks. Other
platforms are unverified on this branch. Do not mark the roadmap delivered
until integration passes.

### 2026-12-15 · combined candidate

Integration commit a1d0b9127417ba198a21b91bf431396cf8435180 combined PULSE
6059577f54 and layers fd7e8d3241. The Mac Debug quick build last reported
96 percent before the build volume became unavailable. No CTest result
from that build. The combined layer graph is empty and the compute catalog
passed 204 entries. The partial audit passed 15 manifests. Strict readiness
remains blocked by pending checks, roadmap inconsistencies and stale reports.
GitHub Actions 49608276438 found 20 unlisted environment flags and stale
docs/runtime-flags.md. Update tools/flags/runtime_flags.json and regenerate
the reference. No runtime behavior or public operations change.

bec94cae20 incorporates main through d9ffc3519f. Commit
246c3f49202c0176f6408c229d0c69c9d9a7f988 incorporates the evidence and
handoff from PULSE 4c560e0f49. Site validation passed 290 entries.
Rerun the Mac gate on the synchronized candidate when the build volume returns.

### 2026-12-15 · CI flag catalog repair

9234f08c2facc496b37239988142bbf678b8f12f registers 12 PULSE flags and
eight existing client flags in tools/flags/runtime_flags.json. Regenerated
docs/runtime-flags.md. No reader or default changed. All three Layer
dependencies commands passed locally with 383 flags and 0 problems, 0
tier edges and 9 passing tests. See docs/evidence/engine-layers-5-integration.json
and the adjacent log for the combined checks including 204 GPU entries,
ECS, numeric mode, skills and site. This report covers static checks and
the layer tests only. The Mac quick run and external platform checks are
still required before merging. Next verify CI on the revised candidate.

### 2026-12-15 · platform compile blocker

CI 49609475032 on d906640d908bbe36031624a15ad3710fd219294d passed Layer
dependencies. Android NDK and Linux GCC on both CPU architectures reject
the unused internal slotOfUnit declaration and definition in
engine/game/Progression.cpp. No calls in the game sources. Remove both
without changing diagnostics, progression lookup behavior or persistence.
PULSE aee60945ea adds the interrupted Mac run note. The build volume
returned with logs through 97 percent. Stopped the subsequent incremental
build before tests to sync main f60abfa90b (ECS E3.6 through E3.8).

### 2026-12-15 · unused progression helper

277c4614242d088ce68a137f5d6c83c5b45c18e6 incorporates ECS E3.8.
6b7532d564c0b9bc9d1d561528a51b6d5bcae86f removes six lines in
engine/game/Progression.cpp. The standalone Clang syntax check using
the aiverse_game compile flags with -Werror=unused-function passed.
No changes to compiler diagnostics. The layer and runtime flag checks
and partial compliance audit passed. Next rerun CI and the Mac quick suite.

### 2026-12-15 · Android NDK verification

CI 49611669316 on d7ee2d9ddd713575dd27023bbc466a5de96cb9d7 passed the
layer job and reached the video encoder in both Android builds. Reproduced
the unavailable AMediaCodec_getInputFormat call with the real NDK targeting
arm64 API 26. The API was introduced in 28. Keep the existing minimum SDK
and packed NV12 fallback. Resolve the optional query on older targets and
check the undefined symbols in both builds. A device run is still required.

### 2026-12-15 · MediaCodec availability fix

2f0af3da23fadeece88fb5d50433d9100e7a524f updates CMakeLists.txt and
engine/video/android/VideoEncoderAndroid.cpp. Android targets below 28
resolve the optional input format query through libdl and use packed
NV12 when unavailable. API 28 and newer still call the API directly.
docs/evidence/engine-layers-5-ndk.json and its log record real NDK
compilation with warnings as errors for ARM64 APIs 24, 26, 28 and 35.
llvm-nm confirmed no required query symbol below API 28 and a direct
reference on newer targets. Layer, flag and GPU catalog checks passed.
Next verify both Android builds and the emulator in GitHub CI. Device
encoding and the full merged Mac gate remain unverified on this commit.

### 2026-12-15 · View dependency guard

The Mac quick run on 197db15c1c7f13f4670138533300e536837e70f7 compiled the
candidate and reached CTest. view_genre_boundary rejected typed game
dependencies in the planet adapters. Move those 13 headers from the generic
View to engine/view/game/caverns, the presentation owner of GameView.
Keep both architecture guards unchanged. Update the native example, test,
numeric path inventory, documentation and skill. The rest of CTest is
still running on the earlier tree.

### 2026-12-15 · Caverns presentation verification

0807d2a8b1be840ea7dcf36220c5721ecdd3b635 moves 13 planet game adapters
to engine/view/game/caverns and updates consumers. No header logic,
tier definitions or guard changes. tools/view/check_view_dependencies.py .
passed. Engine tier debt 0, layer tests 9 passed, ECS and numeric checks,
GPU catalog (204) and skills (339) passed. Standalone Clang syntax checks
passed for TerraWeaveCavernsPlanetGiViewFrame.h at its new location and
tests/terraweave_caverns_planet_collision_test.cpp. Repeat the Mac quick
gate on the updated tree. The first run remains evidence of the original
View dependency failure only.

### 2026-12-15 · platform template class ownership

CI 49615757690 built the Android plugins APK on 197db15c1c, then its
isolation check counted com.aiverse.platform.SystemSpeech as an
unselected plugin. The template includes three mandatory Java classes,
and AiverseActivity invokes SystemSpeech for accessibility. Require the
exact template classes together with the selected plugin classes. Keep
the dependency, repository, manifest, native and mock checks intact.
4fcd4aa8c7d18d3acdabfcff1eb0c1295d901e4f incorporates main through
ff137d8b2f including project migration support. Site check passed 291
entries. The full Mac suite is still running on the earlier candidate.

### 2026-12-15 · Android plugin isolation

5a6a22496d0a00ed76cb65cc7fe122224ecf6b80 updates
.github/scripts/check-plugin-isolation.py. Every generated build now
requires all three Android platform classes in addition to precisely
the selected plugin classes. Local export check passed 23/23 plugin
sets with the Mac aiversebuild binary from the 197db15c1c build.
No SDK or runtime changes. Repeat with the current exporter in CI.

### 2026-12-15 · project migration target in packaged games

CI 49624439435 on 968ce45a15a152eb8fff7f11b9ddcc157ce9266d fails Android
CMake generation because the new host-side aiverse_project_migrate target
requires tools/migrate/ProjectMigrate.cpp in a game-only source export.
CMakeLists.txt must create it only for host tools, tests or editor core.
Check an exported game with the Android toolchain and retain the desktop
project_migrate regression test.

### 2026-12-15 · Android export verification

153c098225b9c53b10480e30258e6a177e751ad2 scopes aiverse_project_migrate
in CMakeLists.txt to the targets that actually link it. A skirmish
Android --generate-only source export with no tools/migrate configured
for arm64-v8a API 26 with tools, editor, Studio, headless and tests off.
The first command used the wrong toolchain location. With the installed
NDK toolchain, generation passed, TargetDirectories.txt contains no
migration target and aiverse_video/fast compiled the Android codecs and
linked libaiverse_video.a. This is not a full APK or device test.
Next check the API 5 host migration tests and both Android CI jobs.

### 2026-12-15 · speech tool in desktop game exports

CI 49626245928 on cc7a825806ada4722b00fd4c319e5000c3c8a4cf reported
missing tools/speech/say.cpp in the relocated game. 7b1e0d12cc incorporates
the PULSE Release evidence from eb7c107e8a. Commit
ebb8b6e5e82a793aba4ec95f7959c45e8f31bf2c applies the speech provider
guard from 59a3b363aa in CMakeLists.txt. python3 tests/build/export_configure_test.py
passed on all 9 export paths. Partial compliance passed for 15 manifests.
The external native library relocation run is pending. The earlier completed
Mac quick on 197db15c1c ran 987 tests in 2368.86 seconds with 979 passes,
7 skips and one failure, view_genre_boundary, addressed by 0807d2a8b1.
Supersede the cc7a825806 rebuild before running the final Mac gate with
the corrected export configuration. Linux GCC also needs a retry following
a third-party package index HTTP 403 during runner provisioning.

### 2026-12-15 · Windows client header isolation

CI 49630423497 failed the MinGW client build. Reproduced on the local
cross-compiler. Its include trace reaches windows.h via ClientPulse.h
and engine/platform/ThreadCpuClock.h. Legacy near and far macros break
the shadow pass, model pose compatibility and ClientLoading.cpp.
Preserve caller macros across the platform include and compile both the
production client and a regression in tests/pulse/client.cpp.

c7ea4cb1cb preserves the Android codec fix from main f369ac6cef and its
explicit libmediandk symbol lookup. All four ARM64 NDK builds passed with
dlopen and dlsym references and no hard API 28 import, superseding the
previous symbol expectations on API 28 and 35. d9d539ba24 restored PULSE
verification from 2d4ecc0572. a9b0dac6b496893894e8847cca8de7e4f10421b9
aligns with the actual PULSE squash ddc49fadb6 on main. Site 49634959970
succeeded on that squash. Do not duplicate its implementation or media.

### 2026-12-15 · combined Mac and Windows checks

c2bb74df3a8db5cea913c2183f1d24f36a64af23 passed the full Mac Debug
quick suite in 1845.62 s of CTest. 981 passed, 7 skipped, 0 failed out
of 988. Includes 17 PULSE tests, engine_layers, view_genre_boundary,
export_configure and project_migrate. Skips: museum_range_assets,
video_clip_ops, material_technique_frame, model_triplanar_frame,
prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame.
See docs/evidence/engine-layers-pulse-5-combined.json and its log.

7ea252d151150d1c1c3c124db7689d1917e4bbc3 scopes the Win32 macros to
the SDK include in engine/platform/ThreadCpuClock.h. Local MinGW
compilation of apps/client/ClientLoading.cpp and tests/pulse/client.cpp
passed with warnings as errors, including the new macro regression.
See docs/evidence/engine-layers-5-mingw.json. Run the final quick suite
after syncing the PULSE landing and repeat the Windows job in CI.

### 2026-12-15 · tracked owner review

ee561c8c0dc7e43de29ba8fa896806cd3eeb6663 documents header dependency
changes in the studio-runtime-debugger, compute-profiler, gameplay-lua-to-cpp,
structure-upgrade-appearance and nereid-gcc13-arm64-build manifests.
The old NEREID evidence path referenced the pre-e9e778bb16 client location.
Use apps/actor/client.cpp for the evidence and keep the original historical
path in changed_paths. Existing owner statuses and reports are unchanged.
Recheck all manifests against the PULSE landing. The owner authorized
the squash with the existing roadmap conflicts, pending owner checks and
stale path reports disclosed. No checker or baseline was relaxed.

### 2026-12-15 · merged-tree acceptance and exceptions

Main at ddc49fadb6 already includes PULSE and its site frames.
The final combined Mac Debug quick ran on
146d1db53109706b1522ad9aae256bd65334c162 with 6 build jobs, 4 CTest
jobs and debug info disabled. CTest took 1386.34 s. Of 988 tests,
981 passed including all 17 PULSE cases, 0 failed and 7 skipped.
The skipped tests were museum_range_assets, video_clip_ops,
material_technique_frame, model_triplanar_frame, prisma_compositor_metal,
quake3_bsp_frame and lens_metal_frame. See
docs/evidence/engine-layers-5-merged-mac.json and its paired log.

92e84a4c15b7b7c05e3c6a33d0a32fd09b010d69 corrected the NEREID evidence path.
afb8e5bc3f95774477d816a6ce79dd2808f8de5a updated the roadmap and live feed.
The comparison to the full quick found identical non-documentation inputs.
The landing check ran 9 focused CTests against that build, 9 layer regressions,
the architecture and catalog checks, runtime flags and the site validator
(292 entries, 0 errors). See docs/evidence/engine-layers-5-landing.json.
Both layer exception sets are empty. No new ECS or numeric debt.

The authorized exception is limited to inherited readiness and report issues.
The strict review on 92e84a4c15 found 202 done/pending roadmap mismatches and
two duplicate roadmap records. The tracked API review found no uncovered API.
The 13 manifests with moved paths and 5 additional API owner reviews retain
their check statuses and historical test reports. Their check_feature.py
--ready output is in docs/evidence/engine-layers-5-owner-readiness.log.txt
(55 unfinished checks, 38 stale report comparisons and 1 Windows report
whose tested commit is only on a local integration branch). The owner teams
must rerun their own checks before declaring those features ready.
No release readiness or physical device result is claimed.

[CI for the tested source](https://github.com/chromealex/AIVERSE/actions/runs/49637942306)
passed layer checks, Steam plugins and Web with Chromium at review time.
The remaining platform matrix was still pending. Follow the individual jobs
for final results. Verify the Site deployment against the squash on main.
