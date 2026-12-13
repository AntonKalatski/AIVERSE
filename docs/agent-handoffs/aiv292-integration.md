# Mobile and museum integration • 2026-12-03

Branch feature/aiv292_mobile_museum, base 2ce8554e855cffc0cf1b0def4063d0dd15a6e3f9. Mobile implementation da9360dc5ef57329b6bc025d77b1d7ca82cfdde5. No API or save changes. For 3.2.0 document iOS 15 alignment, bounded Android compilation and GPU shutdown, browser mobile defaults. Original PR heads 146175ae5, bf1bdbf69, 2fbd4124b, a2e49a984, d8ff2cf8f. Preserved buffer allocation errors in engine/gfx/gl/GfxGL.cpp. Original #297 FPS numbers do not describe this revision.

BUILD_VOLUME root $BUILD_VOLUME/AIVERSE-builds/aiv292. Debug cmake --build all-tests --target aiverse_android_gpu_exit aiversebuild --parallel 12 succeeded, ctest -R '^android_gpu_exit$' 1/1. NDK 27 arm64 API 26 clang++ -std=c++20 -fsyntax-only engine/platform/android/PlatformAndroid.cpp initially found a missing lambda capture, fixed and passed with and without AIVERSE_WITH_VULKAN. bash -n tools/perf/android-bench.sh passed. Initial positional CLI export rejected, corrected aiversebuild --target android --project ~/.aiverse/packages/templates/skirmish --generate-only --no-pack emitted compile=3 with --jobs 3 and compile=19 automatically, link=1 both. cmake --preset ios -B ios configured and generated with deployment target 15.0. No device attached via adb. NOT RUN S7, real browser performance, Windows, Linux EGL or full iOS build. Original CI runs 47071039679 and 47071059638 interrupted, latter also EGL_NOT_INITIALIZED. Verify surfaceless Mesa in CI. Check S7 driver loss and first frame separately. Next combine museum on this branch, verify feature coverage and run Mac quick.

## Museum, MACRO and TerraWeave • 2026-12-03

597c4c7314483cd99f8fe705014e7f7762673840 integrates 5f16a478d (#289 contains cb5bdba55 from #288) and #276 at 60b5054dd. 807deb807 had already imported the earlier MACRO work. Compared its 997 paths against #276 history, used 18e356fd0 as the nearest content baseline, restored nine missing evidence files and applied the later delta including engine/render, engine/world, apps/editor, tests, tools, site and demos. Kept checked visibility and byte overflow guards in RtDeform, retained main roadmap completions and museum-specific outstanding verification. No intentional save format change. Demo film exceeded repository limit. Re-encoded demos/museum/homepage/atrium-loop.mp4 to H.264 960x540 24 fps 9,142,417 bytes, full decode and 189.166667 s duration confirmed. Source remains on #289.

After CMake regeneration (initial target missing), Mac Debug focused CTest passed 7/7: macro_material, geometry_clipmap, height, GPU contract, coverage, masked and android_gpu_exit. Corrected missing session initializer warning. tests/render/museum_coast.py passed using Python 3.10 with numpy and PIL after dependency errors on other interpreters. tools/skills/catalog.py check passed 310, tools/layers/check_layers.py and tools/genre/check_registry.py passed. Initial partial audit found three uncovered terrain paths and one invalid performance exclusion. Main advanced to e9f75527a. Next sync release metadata, fix coverage, repeat verification. Full Mac and visual cross-platform acceptance pending.

## Release sync and platform evidence • 2026-12-03

9ab4e3ab903dc264e38f5429b0b4ade340bfb6d5 merged origin/main e9f75527a into the feature branch. Retained CMakeLists.txt 3.2.0, Emscripten threading and both feature-policy entries. Updated docs/features/{android-gpu-exit,terraweave-geometry-clipmap}.json. No public or persistent format changes. The first quick run on 58fc34ea0 encountered in-progress CMake merge markers and failed configuration. Repeated on 9ab4e3ab9 in $BUILD_VOLUME/AIVERSE-builds/aiv292/all-tests/test-reports/20261203-145902-18476. Development audit passed all 33 manifests. Initial strict audit rejected stale reports, absent source ancestry and missing platform/capability verification. Keep #299 draft. CI https://github.com/chromealex/AIVERSE/actions/runs/47134082678 queued at inspection.

See docs/evidence/aiv292-platform-checks-9ab4e3ab.json for the rerun. A separate simulated SDK with two serials, aapt2.exe and CRLF responses completed all four --no-build --cases quick rows, targeting SECOND and parsing temperature 321 and thermal status 2. No hardware measurements from that fixture. S7 not attached. Android preflight addresses a failed first barrier and stops Vulkan empty frames, not the driver cause or a later independent failure after a successful preflight.

Web Release aiverse_renderbench built with emcmake -DAIVERSE_PLATFORM=web -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_RENDERBENCH=ON and previous museum-desktop-web/web-content and museum-chunks on BUILD_VOLUME. Physics was missing from the first configure. Restaged via demos/museum/stage_website.py after an early staging attempt preceded the final JS link. Old desktop downloads used only for local staging, no desktop distribution published. Playwright used tests/render/museum_retina_browser.cjs with per-engine runs, resource timing and screenshots on localhost, COOP/COEP, during concurrent Mac builds. Both visits reached interactive walk, accepted click/key 2 and retained a healthy WebGL2 canvas. Chrome 1533x939 temporary context 65.421/63.153 s, WebKit 1533x939 48.907/62.339 s. Temporary profiles re-transferred 30/31 and 31/31 archive parts respectively. Chrome persistent profile 1280x800 82.543/67.950 s, startup transfer 252856762/0 bytes, 31/31 parts reused. See docs/evidence/aiv292-museum-chrome-repeat.png. Day on Low looks dark. These are startup checks, not performance acceptance. Verify lighting and real mobile devices. #298 also reports deferred terrain link failures, restore crashes and slow first-map compilation in skirmish. Museum pixel cap is opt-in. This integration retains WebGL buffer allocation checks, so original #297 timing is not transferable.

Mac quick on 9ab4e3ab903dc264e38f5429b0b4ade340bfb6d5 completed with configure/build/CTest PASS. Command ./run-tests.sh --quick --build-dir $BUILD_VOLUME/AIVERSE-builds/aiv292/all-tests --jobs 20 --ctest-jobs 4. 622 passed, 0 failed, 6 skipped out of 628 in 1122.99 s. Skips museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame. bcd4ccf7529e020f089ebb27997682562362b5bd recorded mobile evidence. check_feature.py --ready passed ios-minimum, android-bench-windows, aiversebuild-android-job-limit. tests/feature_gate_test.py passed 23/23, check_contracts.py passed. feature_registry.py --base origin/main lists 10 inherited errors in feature-gate, site-roadmap-layout-fix, webgl-popup-recovery and webgl-shader-allocation-fix. No edits to these owners. Main has since rolled forward to the 3.3.0 development cycle. Next retain the new release metadata, address compiler warnings, use always-on test checks and rerun verification.

## Release checks and mobile integration, 2026-12-03

6017efb3a1a0c030fb6e86bc0f62c3ad5c175af9 integrated 21450a581. Migrated disabled assertions in the imported tests to AIVERSE_TEST_CHECK, completed initializers in tests/render/macro_frustum_estimate.cpp and related fixtures after Linux ARM job 144351316675, and addressed warnings in apps/renderbench/main.cpp and engine/render/GeometryScene.cpp. No save format change. Mac command as above passed all three stages, 622 passed, zero failed, same six skipped in 1048.62 seconds. See docs/evidence/aiv292-mac-6017efb3a.json. Release -O3 -DNDEBUG focused Android exit, frustum estimate, clipmap height and coverage passed 4/4. Three MACRO standalones passed -DNDEBUG -Wall -Wextra -Werror. Web Release JS and wasm matched the staged browser build byte for byte. Chrome WebGL probe replaced the benchmark entry point, retained runtime objects and simulated coarse touch, Mali and allocation failure. All four profiles passed. Initial desktop median for 500 uploads of 4x4 pixels was 60.645 ms legacy and 157.785 ms checked under concurrent load. This measures API overhead only. Next integrate upstream LightBake 70ee6e98b and recheck the combined tree. S7, Linux CI and full GPU acceptance remain open.

## Integration c6b187f8945b6bdb2fe73ca20b5375c8bbc068aa

Incorporated 70ee6e98b22b46caaec28d983fc00d835c44bbe7. Resolved docs/agents/feature-policy.json by retaining both owners and all policy entries. Kept upstream internal sections in docs/physis.md and docs/prisma.md and appended snow and MACRO notes. Same Mac quick command on BUILD_VOLUME passed configure, build and CTest. 623 passed, 0 failed, same 6 skipped of 629 in 1894.67 s. See docs/evidence/aiv292-mac-c6b187f89.json. Updated museum JS and wasm and verified all startup chunk hashes. Chrome 1280×800 persistent profile first walk took 87.088 and 109.919 s under load, 252856762 then 0 bytes for 31 startup chunks. Cache reuse did not ensure faster startup. See docs/agent-handoffs/web-recovery-terrain.md for subsequent code in #298. Android SDK plugins job 144399736825 failed to fetch dependencies from Maven Central with HTTP 429. Next check the integrated Web Audio change on a clean checkout.

## Platform verification on 0db49c95440adfddc5abf8af26e633a7bc3354d1

This revision and ef18e040002b84f95f46fdce4e93457ea8a3ea81 differ only in handoff and evidence. docs/evidence/aiv298-platform-0db49c954.json records the commands. Android API 26 NDK with and without Vulkan passed syntax. Four synthetic Android bench cases verified SECOND, CRLF and Windows aapt2.exe only. No phone measurements. Project generation verified iOS 15 and Android --jobs 3 with one linker. Seven debug checks, five Release checks including two splash generations, three standalone fixtures, coast, catalog, layers and genre registry passed. Chrome WebGL probe used the retained skirmish runtime with the diagnostic entry point in docs/evidence/aiv298-measurement298.cpp.txt. All four profiles accepted deferred creation, rejected a deliberately unlinked required program and linked the fallback. DPR 2 desktop and hybrid were 1600×960, emulated Mali-T880 was 900×540 and masked touch was 1200×720. Buffer failure returned an invalid handle. Median 500 desktop texture uploads measured 55.950 vs 147.065 ms under load. No physical mobile FPS claim. Next verify the complete Web and Mac builds and review strict readiness.

## Mac quick result for ef18e040002b84f95f46fdce4e93457ea8a3ea81

9cf8be9afacfaa2c0ebf7280658fc0bd816184c1 recorded branded Web results and the seventh passing strict manifest. ./run-tests.sh --quick --build-dir $BUILD_VOLUME/AIVERSE-builds/aiv292/tests298 --jobs 10 --ctest-jobs 4 passed configure, build and CTest on ef18e0400. 623 passed, 0 failed, 6 skipped in 1169.16 seconds. Same skips as before. All eleven MACRO tests and two-generation splash passed. docs/evidence/aiv298-mac-ef18e0400.json records each test. Development compliance passed all 34 manifests. Registry reported four missing logs and six invalid exclusions in upstream manifests. Contract routing still expects the 3.1 release heading in the 3.2 document, both inherited. All 23 feature gate self-tests passed. Next reconcile upstream roadmap audit de66735f3.

## Roadmap synchronization da0c5a2caa5183161bf7979d1534c1f474cfcb0f

99620f5908f2e3584ded8a3787acced8eb6b3132 recorded the Mac gate. Integrated de66735f35b5f923481a53b4b987128b7216b676 retaining both sets of roadmap IDs, the cloud-shadow follow-up and upstream limitations for night sky and subsurface rendering in docs/devlog/systems.json. Compared every non-docs path with ef18e0400 and verified the JS and wasm digests. Browser replay passed again. Emulated touch first/repeat 1596.1/1033.5 ms and desktop 1533.1/1030.2 ms on the same host with existing driver caches. See docs/evidence/aiv298-web-da0c5a2ca.json and docs/evidence/aiv298-platform-da0c5a2ca.json for updated reports. 7 focused debug, 5 Release and four synthetic adb profiles passed again. The performance notes refer to the initial branded run. Next validate the fresh full Mac report and audit all changed manifests.

## Public guide integration 65de03396c7d493b7debd650b15bec9b5cb98a32

18990de6c2a2165d20bc681d0dd43eb965db88d8 recorded the platform and game replay after the roadmap sync. Seven strict feature checks passed. The first site check reported 20 public references to internal handoffs. Wrapped just those references in existing internal markers in docs/physis.md and docs/terrain/TERRAWEAVE.md. The public descriptions and untested limitations remain. Updated the one stale required heading in docs/agents/contracts/index.json to the exact 3.2.0 heading already present in release-site.md. python3 tools/site/build.py check passed all 117 entries and python3 tools/agents/check_contracts.py passed. Next record final verification. The da0c5a2ca run is superseded by these guide corrections. No non-documentation path differs from ef18e0400.

## Combined verification for f045f4e0b19b7c4b0544c0197d1d26db5d6c8551

7563f350e436bc01b294900ec69b2af74aa116e9 recorded the mobile and browser reruns. All seven mobile/Web strict manifests passed. Chrome replay on the same branded artifacts, digest verified and non-documentation paths unchanged, reached the map at 1633.9 / 1112.8 ms on simulated touch and 1707.5 / 1117.2 ms on desktop. Mac quick on BUILD_VOLUME tests298 with 10 build jobs and 4 CTest workers passed configure, build and CTest. 623 tests passed, zero failed and six skipped of 629 in 1078.87 seconds. The skipped cases were museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame. Full run receipts docs/evidence/aiv298-{mac,platform,web}-f045f4e0b.json. These checks leave physical devices, museum visuals and the incomplete imported feature gates open.

## Final disposition for PR 299

405dceff612d5b6a31a2ed5ab22cbd7fbac0589b recorded the Mac receipt and confirmed all referenced tests. d4621acd7a9d33bb6e078fb7911c0717df7dc286 attached the release heading validation to the existing release manifest after the initial partial check identified one uncovered file. Only reports, handoffs and feature records changed since f045f4e0b19b7c4b0544c0197d1d26db5d6c8551. Base de66735f35b5f923481a53b4b987128b7216b676. Site 117 entries and contract routing both passed. audit_compliance.py --base origin/main --allow-partial passed 35 manifests. The strict audit reported 184 findings including dependencies. check_feature.py --ready on the 35 changed manifests reported 84 findings in 23 manifests, 40 uncompleted checks and 44 provenance findings. These counts overlap. Keep draft and leave all source PRs and issues open. Do not squash before acceptance.

PR 300 (496a9d1b0) and draft 303 (f554d6dd7) appeared during testing. They independently address terrain fallback and mobile sizing already implemented for issue 298. Their commits were not merged. The integrated route requires the terrain shader to link before publishing it, while 300 checks the active color variant later. Check HDR-specific behavior separately. Both sizing policies use 720/540 and the existing override. Confirm the device support baseline with the project owner before advertising it. Resolve hardware, Linux and visual acceptance, then regenerate reports from the accepted tree. No public deployment or release.

### Remaining strict feature findings

**android-gpu-exit**

- performance: not ready (not_run)
- platforms: not ready (not_run)

**arbor-bark-specimens**

- docs/evidence/arbor-bark-cpu-scale-metal.json: report for a different tree
- docs/evidence/arbor-bark-cpu-scale-metal.json: tested SHA is not a reachable ancestor

**direct3d-renderer**

- docs/evidence/museum-combined-owners-20261202.json: report for a different tree
- docs/evidence/museum-combined-owners-20261202.json: tested SHA is not a reachable ancestor

**graph-framework**

- docs/evidence/graph-owner-runtime-dec02.json: report for a different tree
- docs/evidence/graph-owner-runtime-dec02.json: tested SHA is not a reachable ancestor

**linux-egl-forest**

- platforms: not ready (not_run)
- tests: not ready (not_run)

**luma-exact-moving-lights**

- docs/evidence/museum-combined-owners-20261202.json: report for a different tree
- docs/evidence/museum-combined-owners-20261202.json: tested SHA is not a reachable ancestor

**macro-microgeometry**

- implementation: not ready (not_run)

**museum-ios-quality**

- docs/evidence/museum-ios-linear-walk-20261202.json: report for a different tree
- docs/evidence/museum-ios-linear-walk-20261202.json: tested SHA is not a reachable ancestor

**museum-macro**

- skill: not ready (not_run)
- mcp: not ready (not_run)
- studio: not ready (not_run)
- inspector: not ready (not_run)
- persistence: not ready (not_run)
- graphs: not ready (not_run)
- performance: not ready (not_run)
- platforms: not ready (not_run)
- dependencies: not ready (not_run)
- handoff: not ready (not_run)
- documentation: not ready (not_run)
- publishing: not ready (not_run)
- docs/evidence/museum-oak-density-metal-final.json: report for a different tree
- docs/evidence/museum-oak-density-metal-final.json: tested SHA is not a reachable ancestor

**museum-oak-moss**

- platforms: not ready (not_run)
- publishing: not ready (not_run)
- docs/evidence/museum-oak-moss-geometry.json: report for a different tree
- docs/evidence/museum-oak-moss-geometry.json: tested SHA is not a reachable ancestor

**museum-shine**

- performance: not ready (not_run)
- platforms: not ready (not_run)
- tests: not ready (not_run)
- publishing: not ready (not_run)

**museum-vivid-shading**

- implementation: not ready (not_run)
- performance: not ready (not_run)
- platforms: not ready (not_run)
- tests: not ready (not_run)
- publishing: not ready (not_run)
- docs/evidence/museum-review-20261203/materials-test.json: report for a different tree
- docs/evidence/museum-review-20261203/materials-test.json: tested SHA is not a reachable ancestor

**museum-walk-controls**

- docs/evidence/museum-combined-owners-20261202.json: report for a different tree
- docs/evidence/museum-combined-owners-20261202.json: tested SHA is not a reachable ancestor

**night-sky**

- docs/evidence/night-sky-native-and-authoring-20261202.json: report for a different tree
- docs/evidence/night-sky-native-and-authoring-20261202.json: tested SHA is not a reachable ancestor

**quake3-bsp**

- docs/evidence/issues-mac-quick-final-retained-20261127.json: report for a different tree
- docs/evidence/issues-mac-quick-final-retained-20261127.json: tested SHA is not a reachable ancestor

**render-subsurface**

- docs/evidence/subsurface-linux-gate-20261130.json: report for a different tree
- docs/evidence/subsurface-linux-gate-20261130.json: tested SHA is not a reachable ancestor

**rt-accel**

- docs/evidence/museum-combined-owners-20261202.json: report for a different tree
- docs/evidence/museum-combined-owners-20261202.json: tested SHA is not a reachable ancestor

**rt-dynamic-geometry**

- docs/evidence/museum-combined-owners-20261202.json: report for a different tree
- docs/evidence/museum-combined-owners-20261202.json: tested SHA is not a reachable ancestor

**rt-reflections**

- docs/evidence/museum-combined-owners-20261202.json: report for a different tree
- docs/evidence/museum-combined-owners-20261202.json: tested SHA is not a reachable ancestor

**structure-upgrade-appearance**

- docs/evidence/issues-mac-quick-final-retained-20261127.json: report for a different tree
- docs/evidence/issues-mac-quick-final-retained-20261127.json: tested SHA is not a reachable ancestor

**terraweave-caverns**

- docs/evidence/feature-gate-e0b95cf24-contracts.json: report for a different tree
- docs/evidence/feature-gate-e0b95cf24-contracts.json: tested SHA is not a reachable ancestor
- docs/evidence/feature-gate-e0b95cf24-catalog.json: report for a different tree
- docs/evidence/feature-gate-e0b95cf24-catalog.json: tested SHA is not a reachable ancestor
- docs/evidence/feature-gate-e0b95cf24-skill-audit.json: report for a different tree
- docs/evidence/feature-gate-e0b95cf24-skill-audit.json: tested SHA is not a reachable ancestor

**terraweave-geometry-clipmap**

- implementation: not ready (not_run)
- architecture: not ready (not_run)
- native_api: not ready (not_run)
- studio: not ready (not_run)
- inspector: not ready (not_run)
- graphs: not ready (not_run)
- performance: not ready (not_run)
- platforms: not ready (not_run)
- dependencies: not ready (not_run)
- headless: not ready (not_run)
- examples: not ready (not_run)
- documentation: not ready (not_run)

**terraweave-impostor-contour**

- docs/evidence/impostor-pr227-integrated-mac.json: report for a different tree
- docs/evidence/impostor-pr227-integrated-mac.json: tested SHA is not a reachable ancestor
- docs/evidence/impostor-pr227-windows.json: report for a different tree
- docs/evidence/impostor-pr227-windows.json: tested SHA is not a reachable ancestor
- docs/evidence/impostor-pr227-ubuntu.json: report for a different tree
- docs/evidence/impostor-pr227-ubuntu.json: tested SHA is not a reachable ancestor


## Readiness follow-up

8c928f94a52e55e11879c72de2789e3d6a3f1543 recorded the initial museum check. The old packaged scene still included macro-meadow-blade. Standard rebinding removed the old model, but the old grass meshes lacked the current fibre tier. Re-export the vegetation on a private scene copy. The current CMake build on BUILD_VOLUME tests298 includes the native renderbench. Its source worktree f045f4e0b and the PR differ only in docs. The new docs/evidence/pr299-owner-tests.json records 112 focused CTests, 4 more cases repeated three times with AIVERSE_COMPARE_PALM_BOUNDS and 16 graph tests, all passing. Next run clipmap receiver readback, MCP and inspector checks.

### Metal terrain and authoring, Dec 3
Tested df06a1c7eec3714c2fb8807591bbba44316c2648 after the owner suite. See docs/evidence/pr299-clipmap.json and its log. M3 Ultra hardware terrain readbacks, clipmap and sky stdio save/reopen, catalog, routing and site checks passed. The real Studio inspector sent all five expected patches to a simulated host in Chromium (docs/evidence/pr299-inspector.png, pr299-inspect.tsx.txt and pr299-browser.cjs.txt). Native persistence was tested separately through MCP. Next validate museum material bindings and device shutdown.

### Museum rebind plan and material check
On 9eb3242c1dfc019f97cd320573cba6170e90e95c the fresh botanical export includes three distant prototypes and nine planter patches. A second bind_scene rewrote coast/field.gltf, then the verifier treated the distant meshes as close-up ribbons. Preserve the independently batched coast field and verify it remains unchanged alongside all planter assertions. docs/evidence/pr299-material.json records a failed combined run. Material authoring, Studio schema and the coast test completed before an incorrect file argument to verify_arbor_moss.py. Retry using an output directory.

### Coast field regression
5ef14deca6097224a1ae3beee21d93274da48e2d changed tools/renderbench/museum_macro.py, tools/renderbench/verify_museum_macro.py and tests/render/museum_coast.py. Python 3.10 museum_coast passed. The full private export retained its field byte for byte and verified all nine ribbons and six oak materials. The old oak camera pointed to the discarded catalog asset, so its report failed. Recapture the packaged oak and relief and repeat Mac quick.

### Linux build blockers, Dec 3
At 8aa633b9188525a0be8364e56fc4735734afe057, Actions run 47166304849 failed in GCC x64 job 144467425942 and ARM64 job 144467426034 on the optional rectangle copy in engine/render/TerrainControlFarPages.h. Clang job 144467426019 found an ambiguous Primitive in tests/render/strata_vulkan_kernel.cpp. Keep full warning flags and all tests. Verify no-change, delta and invalidation behaviour and compile the Vulkan fixture before repeating hosted builds.

### Linux build fixes, Dec 3
9d722d7645aa68551465f3b8c2bd432e31bb7789 in engine/render/TerrainControlFarPages.h and tests/render/strata_vulkan_kernel.cpp. Reuse the immutable map change only on a complete matching delta and disambiguate the model primitive from the graphics enum. Apple Clang C++20 -O2 -DNDEBUG -Wall -Wextra -Werror syntax checks passed for strata_vulkan_kernel and geometry_clipmap_gpu_test. Compiled and ran tests/terrain_control_map_test.cpp with the same flags. Map, palette and atlas mock RHI passed, including unchanged, scroll, dirty, rollback and failed publication cases. Hosted Linux GCC and Clang and the final Mac quick still required.

### Main synchronization
74282736dca89caff226729d221dfb03123c618f integrates 41cf5f3b6. The only conflict was in docs/agents/feature-policy.json. Retained all keys from both parents, rejected duplicate keys and passed tools/agents/check_contracts.py. Repeat the Mac gate and platform checks on the joined sources.

### Superseded Mac run
The build at 5e0c8f102b8f0e344dc3f8d697959751a680efe3 completed. CTest was interrupted intentionally after the Linux changes and upstream 41cf5f3b6 made that tree obsolete. docs/evidence/pr299-mac.json records the interruption. Repeat the complete gate on fbe4c81e1 sources.

### Joined Mac baseline
83649fff4548046e2f7a4a77b0e36e3f60152c85 (same source as fbe4c81e1) passed the complete Mac quick gate. 623 passed, six skipped and zero failures in 1069.56 seconds. docs/evidence/pr299-mac-final.json and its log list all six skipped cases. Next run the opt-in native MACRO tests and finish the Web recovery investigation.

### Native MACRO opt-in
017f08a8bf1d9ad2452c23916d5443fea9af8726 passed seven of nine opt-in Metal tests. docs/evidence/pr299-metal.json records failures of pooled CPU MDI and GPU ICB. AIVERSE_ICB_TRACE=1 and AIVERSE_ICB_PROFILE=1 identified a Metal compilation error in IcbPbrTextures. The far cascade at ID 48 precedes optional textures starting at 26. Preserve IDs and emit the far cascade last, then repeat both indirect draw paths.

### Indirect shader correction
91ef20510c67ee9df29e6d035f4c41255a17d63d moves the ID 48 declaration behind optional textures in engine/render/ModelShaders.h without changing binding IDs. tests/render/macro_appearance_shaders.cpp checks ordering against both low and high optional slots. Diff check passed. Native rebuild and MDI and ICB replays are pending.

### Native regression rerun
835f3080c126f75df649158e249d110f4cc7cba1 points tests/render/macro_appearance_shaders.cpp at kModelMSL. The initial kLitMSL check failed because it contains no model table. The rebuilt shader test passed and aiverse_deferred_loading_tests passed in 37.25 s with live, failed-idle and successful rebind cases. Continue the physical MDI and ICB checks.

### Web loss-time retirement
b3a17ea7ff2baba606eeece0b826c2f966e53833 changes engine/platform/web/PlatformWeb.cpp. Before this change, the two-device fix recovered real terrain after the second loss but Chrome reported invalid deletes from the previous generation. Retire the device on the suspended main loop while lost. Do not dispatch app events between shutdown and re-init. git diff --check passed. Next validate fresh and forced losses, GL errors and repeat loads on both profiles.

### Combined platform and browser checks, ICB sampling
18428c48614c51c45bfb58729415bc9d18852c8a and 18fe289e080c0070808b8b1d4fb7378c284a274e record docs/evidence/pr299-platform and pr299-web-joined. Both Chrome profiles recovered terrain after explicit context loss and reload. Galaxy A05s separate QA app saw an input ANR on first launch and about 21.6 FPS on retry before lock and manual termination. No normal exit claim. Further device checks cancelled at user request.
6579bc1d16ca81ecb3cbb18ab2c83dd757e19951 includes main 587126223 and retains both sets of entries in docs/agents/feature-policy.json. Retest this tree. In tests/render/macro_renderer_materials_metal.cpp the 96px ICB view maps 12 mm to 24 px. At most 0.95 mm per grain gives 1.9 px below macroGrainVisibility in engine/render/MacroAnalyticShaders.h. Diagnostic 384px run passed, with 8394, 8432 and 11022 nearer pixels in modes 2-4. Update the fixture resolution and rerun native targets.

### Physical ICB fixture
f8bfb50e624c5b58ac41bba52f6c86ef6805dd77 updates tests/render/macro_renderer_materials_metal.cpp to 384 square for all reference and actual captures. Diagnostic passed all four physical modes and opt-out. Diff check passed. Next run all opt-in Metal tests and standard quick.

### Opt-in Metal validation
8e113b4c523c381f4367610c4c5de6bde8e4ef5a records docs/evidence/pr299-metal-joined.json and its log. The nine opt-in tests, including pooled CPU commands, GPU ICB and gallery, passed. Return to the default configuration for the complete Mac quick suite.

### Standard Mac suite
9e3b3af932dc7d9390c73386e916646e62da82be records docs/evidence/pr299-mac-joined.json and .log.txt. Command ./run-tests.sh --quick --build-dir "$B/all-tests" --jobs 8 --ctest-jobs 4 on the integrated source. See recorded skip list. Next recheck the owner cases and merged manifests.

### Focused owner tests
4e5035074725ddefb92aa11b1a4245f5a47a2aab records docs/evidence/pr299-integration.json and log. Three repeats of vegetation and forest tests plus the owner subset and native Metal receiver passed. Next rerun the full quick gate with building routes from 46aa2a080.

### Linux ARM64 job 144503122844
Run 47176255401 at fbe4c81e1900bd69d8387c99ffce0d86db990c5a failed during link. Both tests/render/rt_deform_visibility_vulkan.cpp and tests/vivid/vulkan_vertex_override.cpp defined main while CMakeLists.txt links the complete aiverse_runtime object library. engine/platform/linux/PlatformLinux.cpp provides main and requires aiverseMain. Use the same callback as the native runtime-backed forest test. Keep all shaders, skip rules and test assertions intact. Check Clang objects and rerun hosted GCC.

### Runtime callback fix and Windows follow-up
ba94dfcd7af5ccce091a88284991427c5fdd5cdc changed tests/render/rt_deform_visibility_vulkan.cpp and tests/vivid/vulkan_vertex_override.cpp. Strict Release Clang compilation passed and nm showed aiverseMain(int, char**) with no competing main in each object. Hosted link pending.
Windows MinGW job 144503122319 found the same GCC 13 optional copy warning in engine/render/TerrainControlMapRhi.h that the far-page path previously had. source.lastChange() returns a const reference. Borrow only a present dirty rectangle from the validated transition and retain existing full/empty semantics. Recheck both affected objects and run the CPU regression.

### Atlas change and route verification
0c80231ec744e4de05c929b491bb7eb77b753d67 changes engine/render/TerrainControlMapRhi.h. Cross-compiled tests/terrain_control_map_test.cpp and tests/geometry_clipmap_gpu_test.cpp as optimized MinGW GCC 16.2 objects with CI warnings as errors. Clang CPU terrain/atlas test passed, as did strict syntax checks for clipmap and STRATA Vulkan. GCC 13 on GitHub is still pending.
b597d28f999a6788b3ab9794ffff8fb2372331f3 records docs/evidence/pr299-route-platform.json on 2849e6cad before the Linux entry and atlas fixes. Browser restoration and repeat, site, authoring and platform probes passed. Revalidate the new source including the two fixes, physical Metal, Mac quick and the hosted builds.

### Opt-in Metal validation
21910a1fd0f7eebcfebabb0eb9c030e1eeeb5668 records docs/evidence/pr299-fixed-metal.json and its log. The nine opt-in tests, including pooled CPU commands, GPU ICB and gallery, passed. Return to the default configuration for the complete Mac quick suite.

### Standard Mac suite
7df451b9bf7c6ce407509fe3dfb7100e4ad1ee00 records docs/evidence/pr299-fixed-mac.json and .log.txt. Command ./run-tests.sh --quick --build-dir "$B/all-tests" --jobs 8 --ctest-jobs 4 on the integrated source. See recorded skip list. Next recheck the owner cases and merged manifests.

### Repeated owner tests before sync
478067d54703f54c3be00478dcdde71c29103c2e records docs/evidence/pr299-fixed-owners.json and log. Repeated forest and vegetation tests, focused owner suite and native receiver passed. Repeat with upstream changes.
