# Site system catalog – 2026-12-13

Branch feature/aiv20261213_site_systems, site owner (build). Intake 9ee38678757bb5b33d8e294c95a2ea2c459f70b4 from main 6f519a770c018b482279fd8c9a1df5469202e590.

Scope: tools/site, site, docs/devlog. Expand the public directory from 11 flagship and 18 core pages using existing engine documentation, published media and demos. Keep roadmap ownership and bookmarked posts. No engine, API or save changes. Manifest docs/features/site-system-catalog.json and policy mapping registered. Baseline python3 tools/site/build.py check: 253 entries, 0 errors. Regenerated the feed. Implementation and Mac quick NOT RUN at intake. Next: build and check all locales.

## Directory and diaries

Implementation ec312319e7ad7162963618e3fbbdbbcaa00e6e72. The registry in docs/devlog/systems.json gives 64 pages including the existing render topic, 11 featured and 53 grouped. tools/site/build.py and render.py generate topic jumps, diary links and localized pages. site/index.html and eight translations, site/i18n, site/style.css, site/devlog.js and site/live.js share the catalog. See docs/devlog/README.md. Older posts keep their original URLs. Fixed one UI maintenance item filed as an unnamed feature card by moving it to the UI roadmap without changing status.

Before commit, python3 tools/site/build.py check returned 253 entries and 0 errors. python3 tests/site_web_demos.py passed 7 tests. First local build passed the built site check. Inspected Chromium at 1360 and 390 CSS pixels. Adjusted sticky header clearance and added the featured count. Full refresh and unfiltered Mac quick (Debug without symbols) started on ec312319e7, results pending. No CI run yet. Next align the public roadmap display with the catalog while retaining the existing policy IDs, then verify the final tree.

## Roadmap projection and website capture

41430400c0c24f6a313c98917bf437e38664f272 adds the displaySystem projection in tools/site/{build,render}.py, docs/devlog/README.md, systems.json, live/site.json and the daily chunk. The new build-system-directory post uses the actual Chromium directory screenshot. No changes to the engine, policy owners or release dates. Existing UI sprite links preserved.
The earlier preliminary Mac build was interrupted at 17% (exit 143, tests NOT RUN) to rebuild this combined version with 20 jobs. The earlier Chromium parity suite passed 39 cases. On 41430400c0, python3 tests/site_web_demos.py passed 8 cases. python3 tools/site/build.py check --site "$SITE_BUILD" passed with 254 entries. Across nine languages 576 system pages had 37,071 local references, all present. All 618 roadmap records retained, 58 groups. New browser test in tests/site_live_parity.mjs counted 0 instead of 1 after the diary click. The post exists in the HTML. A separate trace waiting for DOMContentLoaded saw 1 blog post and 1 filtered live post. Next wait for the diary element explicitly and rerun. Private path scan clean on the diff, generated text, images and zip members.

## Browser synchronization

3f406fe97a746801cd085347f83c1d81ffbe9e1e changes tests/site_live_parity.mjs only. Waiting for the first diary item before counting it succeeded three consecutive times with ONLY='related posts' node tests/site_live_parity.mjs "$SITE_BUILD" in Chromium. Initial eight Python checks for 41430400c0 are in docs/evidence/site-directory-1213.json. Next record fresh evidence for the entire scope, finish Mac quick on the final tree, then check Site and Pages.

## Final site evidence

Manifest and fresh report commit 5d2210da823caa5761aef3a5d723f40e540cee07. Tested d6a38c357e0cc98b6aa4df25105ea9f263b419e3. The built payload was unchanged since 41430400c0. The Python generator reported 1,377 pages, 254 entries and 507 media files. English homepage HTML was 89,810 bytes. In docs/evidence/site-directory-verified-1213.json and matching log, built-site check 0 errors, 8 Python tests and 40 Chromium checks passed. Browser checks cover nine locales, three live lists, daily paging, search, offline fallback, and the LIQUA diary and filter. Layout inspected at 1360 and 390 CSS pixels. Safari and Firefox NOT RUN. No game client changes, new web build or release tag. Next verify feature policy and run the complete Mac quick gate on the exact squash candidate. Check the Site workflow and Pages after push.

## Main integration review

Branch tip before this note fc25cbf521cfaabebd06ab3c5df0edee2ae899be. Base 6f519a770c. The user explicitly approved publication after a green Mac quick run with an exception only for the existing registry issues. Both check_feature.py --ready and audit_compliance.py --base origin/main report 172 errors, all inherited (170 pending manifests on completed roadmap items and two duplicate mappings). Compared feature_policy.roadmap_report on origin/main (173 errors) with readiness_errors on the branch (172). The initial equality check failed because moving the misplaced UI item to its roadmap resolved rmlui-document-destruction. Set difference confirms zero new errors. check_feature.validate with ready=True and verify_git=True returned zero errors for the catalog. No other manifest, prerequisite, approval, or check changed. This is a site update without engine release notes or format changes. Next run unfiltered Mac quick on the exact candidate before publishing.

## Mac gate and upstream repair

The initial combined build at 41430400c0 stopped during final linking due to disk space. Tests did not start. After space recovery the complete Mac quick run on local squash aaccb72e33f9c987048c1177f223f4921373525d (tree of 9c9334deb1801f0f77be16f4041649b94f918bf8, parent 6f519a770c) built successfully. Command `./run-tests.sh --quick --jobs 20 --ctest-jobs 6 --debug-info none --build-dir "$BUILD_ROOT/all-tests"`. CTest reported 930 passed, 6 skipped, 1 failed out of 937 in 1245.13 seconds. The failure in compute_twin_catalog was the missing UiTouchScroll exemption row in main. Publication withheld.

Sync 9ee87ad9e69df7f3e925ddec442887facdbbe5aa incorporates main 7381c568283cf78d792255c83a97e7dd41768c12 with its own fix in engine/compute/ComputeTwinCatalog.h. No engine diff against main. python3 tools/compute/check_twin_catalog.py . passed (177 algorithms). python3 tools/site/build.py check passed (254 entries). python3 tests/site_web_demos.py passed 8 cases. No new registry errors and the site manifest remains valid. Next repeat Mac quick on the refreshed squash. Only the original registry exception applies.

## Refresh after test changes in main

Mac quick for cbc91b046480626ff1f24964f2a1b10337554c8c (parent 7381c56828, branch tip 5b4e622eb7da5c326fe0578662c6c5453fdf6fb0) interrupted at 93% during compilation, exit 143. CTest did not start. Upstream 85c96949eb changed tests, CMake and editor code. Sync 8cfae8a1da01804a016f704bd5e734e570048316 takes main 85c96949eb39ae3bea110c7ba679cc570953d60e into the source branch. No catalog changes. Next recheck readiness and run the complete Mac quick suite on the new combined tree using the existing objects.

## Upstream diary refresh, 2026-12-14

On local squash 06508fca529761bb2a385495dd06423b3018ab73, parent 85c96949eb, full Mac build succeeded and compute_twin_catalog passed. With 10 parallel tests aiverse_net_tests failed two checks on local room discovery. Stopped the run, then the isolated network test passed in 136.66 s. With six parallel tests the network check passed again but spatium_segment_cells, spatium_lights_jfa44, spatium_gpu_builds44_cpu and spatium_structures44 exceeded their limits under heavy concurrent compilation. Stopped that unsuccessful run too. No test filters or timeout changes for the full rerun. Main moved before the next gate.

Sync 9cf0420e00c14888e88f6901d911f1d2eb42dc34 with main f9c642888613f3fa79e6f568c392aedf185e5f23. Regenerated docs/devlog/live/site.json and the 2026-12-13 chunk from both sets of sources, retaining the updated WebGPU post. Built and checked the site, 254 entries and zero errors. All 8 Python and 40 Chromium checks passed in docs/evidence/site-directory-synced-1214.json. Verified 576 localized system pages, 37,071 local references with zero missing, and all 618 roadmap records. Inspected 2,385 generated text and image files and 148 zip members. Broad path patterns also matched generic documentation examples and virtual filesystem defaults. No private local paths found. Next repeat the time-sensitive tests and full Mac quick on the exact new squash before main.

## First successful full Mac check

The refreshed site evidence and handoff are in 9767c98687b1a00c13f8975d62b7e6df38cbeed7. All four prior SPATIUM timeouts passed with their original limits in sequence (19.54, 75.16, 13.99 and 22.26 seconds). On squash 3b4f152a9b5487d8a02cc77adc32e9e95c5f3d7a, parent f9c6428886, the full Mac command ./run-tests.sh --quick --jobs 20 --ctest-jobs 5 --debug-info none --build-dir "$BUILD_ROOT/all-tests" passed all three stages. CTest in 1510.89 seconds, 931 passed, zero failed, 6 skipped (museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame, lens_metal_frame). The network, SPATIUM and computation catalog tests all passed. Upstream moved during verification, so this squash was not pushed.

Sync 80fa2d98fac23947084a453e90f38bb8d74eca94 takes the WebGPU update from 64788d8b6906ab60e0284a97ea9256a820525965. No changes to the site feature paths. Next recheck the combined commit on Mac and verify Site publication.

## Numeric mode diary refresh

On 9e217f512703760577a5622e08092fc253564f2f, parent 64788d8b69, configure and build passed. nav_sparse_anyangle timed out after 240.11 s (navigation suite, previously passed in 236.77 s). Interrupted the unsuccessful run after main advanced by another 1,044 files. No timeout or test changes.

Sync e1bd543735edf56a1068c6b6fbbec43a9324e3a6 with main 1ce069c60a902b8afa5e3e19b5658fe44b8c8c6e brings the upstream roadmap status change and float-engine diary into docs/devlog/live. Rebuilt and verified the site, 255 entries, 0 errors, 8 Python tests and 40 Chromium checks in docs/evidence/site-directory-latest-1214.json. All 618 roadmap records retained and 37,071 local references resolved on 576 system pages. No private local paths found in 2,385 text and image files and 148 archive members. Site-only changes against main. Next check readiness and the combined tree before publication.

## Mac gate with numeric mode and web device policy

Branch bca22132b0f251d3058a3a5ca7e14e0125f7a478. Full Mac quick on b4c7c854cbfaa19fc22435fd7a159b357062fbf9, parent 1ce069c60a, passed configure, build and unfiltered CTest. Command ./run-tests.sh --quick --jobs 16 --ctest-jobs 5 --debug-info none --build-dir "$BUILD_ROOT/all-tests". CTest in 1231.75 seconds, 931 passed, zero failed, 6 skipped (museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame, lens_metal_frame). nav_sparse_anyangle passed in 221.56 s. Pre-push check stopped publication because main had moved.

Sync f505abedde7649bc40cbfa76045ba2105c04549d includes 30bfe6b85562f7e7b72714619a083a46df143713 and regenerated docs/devlog/live from the latest WebGPU and catalog posts. Updated browser and generator results in docs/evidence/site-directory-device-1214.json. All 618 roadmap records retained, 576 system pages, 37,071 local references, no missing files. Next verify the combined tree and check deployment.

## Mac gate with mobile device policy and current SPLAT entry

Branch 35ef4db00eaf31a7d86bfd54b164885a37b20054. The Mac run on squash 0c2ccb1ba1aa7a99eb4f709201163cbd8dc1043b with 5 parallel tests saw one timeout in nav_sparse_anyangle (240.16 s), 930 passed and 6 skipped. Full repeat on the same commit with ./run-tests.sh --quick --jobs 16 --ctest-jobs 3 --debug-info none --build-dir "$BUILD_ROOT/all-tests" passed all three stages. CTest in 1678.73 s, 931 passed, zero failed, 6 skipped (museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame, lens_metal_frame). Navigation passed in 208.93 s. No tests removed, time limits unchanged. The push check detected a newer main.

Sync c79079836be262836295c9736ab77298a7605377 with d59e0e074448165143dcebd589e4f66a44ab7ef2. New legacy SPZ roadmap record appears on the SPLAT page via displaySystem in docs/devlog/systems.json, original render policy and milestone unchanged. Updated live feed and test evidence in docs/evidence/site-directory-splat-1214.json. 619 roadmap records retained, 255 diary entries. Next repeat the unfiltered Mac gate and check the deployed site.

## Full Mac gate with the SPLAT update

Branch 5cf0c1da6fc77050bbaf0d4ef88bdbca20d00fed. Squash bcc500b0fb173c7237cf430f7f86fb9f2eb8a6a4, parent d59e0e0744. Full Mac quick passed configure, build and CTest in 1572.48 s with 931 passed, zero failed, 6 skipped (museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame, lens_metal_frame). Command ./run-tests.sh --quick --jobs 16 --ctest-jobs 3 --debug-info none --build-dir "$BUILD_ROOT/all-tests". Site check 255 entries, zero errors. Git rejected a normal push because main advanced after fetch. No published changes from the rejected attempt.

Sync 955f417d46bea6b2ca3c4c06e40497db9269712d includes d4cd5c95b619a52745bd9b9dd80cb374ea64d296. Site inputs unchanged. Next run unfiltered Mac quick and check main and Pages.
