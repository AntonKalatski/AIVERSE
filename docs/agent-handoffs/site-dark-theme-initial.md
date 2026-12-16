# Website appearance, 2026-12-15

Build / website, branch `feature/aiv20261215_site_dark_theme` from 545f42b40731f2a9ccc3a00dd937facccb9950b7.
Use the shared header and palette for static and generated pages across nine languages.
Verify system changes, saved overrides, unavailable storage, readable controls and mobile layout.
No changes to native APIs, games or saves. Tests pending implementation.

## Planning

58a474392b7687e94f488de107870718282f1bbc added the build roadmap item, live feed,
policy mapping, ownership row and pending feature manifest. Ran
`python3 tools/site/build.py feed` then `python3 tools/site/build.py check`
on the staged content, 287 entries, zero errors. CI and browser checks NOT RUN
at planning time. Next implement the shared header and theme.

## 2026-12-15 implementation

4e55f24a19f889dcc6d398ede478e1b7a0d39b25 adds site/theme.js, site/_layout.html,
site/style.css, all nine site/i18n dictionaries and tools/site/build.py injection.
Tests are in tests/site_web_demos.py and tests/site_live_parity.mjs. See docs/devlog/README.md
for the browser-only choice. No API, save format, simulation or demo runtime changes.
Precommit `python3 tests/site_web_demos.py` passed 9 tests. `python3 tools/site/build.py check`
passed with 287 entries. `python3 tools/site/build.py build --out "$BUILD_ROOT/preview"`
built 1386 pages in nine locales. Early screenshots used a missing stylesheet and an older
generator during the build. Discarded those captures. A browser check during generation
timed out waiting for dark mode. With the localized pages present, both checks passed
using `ONLY=theme node tests/site_live_parity.mjs "$BUILD_ROOT/preview"` with cached
Chromium. Adjusted search placeholder contrast and tablet navigation after inspection.
CI and merged-tree Mac quick NOT RUN at this stage. Next include captures and run
the full site suite against the rebuilt pages before integration.

## 2026-12-15 documentation

ec1089e3e051d67821bad52082a7c679d525233f adds docs/devlog/entries/2026-12-15-build-site-theme.json,
the two corresponding Chromium captures in docs/devlog/media/2026-12-15-build-site-theme/
and regenerated live JSON. Ran `python3 tools/site/build.py feed`, then
`python3 tools/site/build.py check`, 288 entries, zero errors. Checked documentation at
768, 900 and 1440 px, diary at 390 px and brand at 320 px. No public API or save impact.
Base 545f42b407 had 202 roadmap policy errors, none added by the theme. User authorized
those exact exceptions after a green Mac quick. New main 5d29655ded adds the pending
engine-release-420 validation. Next reconcile the feed with the release, rebuild, run
the local feature checks and the merged-tree Mac quick suite. CI and publication NOT RUN.

## Release synchronization

ab0ffeb11f63ef33b72d7d7218dc5ab8a2d9c993 integrates main 5d29655ded9aa1a75eaf228b0662e85fbe1fb5b3
into the source branch. Regenerated the conflicting docs/devlog/live/site.json from both
sources with the release's shipped fallback. Prepared the roadmap item and diary status
for the squash. No engine changes relative to main. Feed check passed, 288 entries.
Two theme tests passed in WebKit 27.2 against the 288-entry site before release refresh,
using the same Playwright cases with the WebKit launcher. Safari and Firefox not tested.
The user also allowed the engine-release-420 pending-check error in addition to the prior
202 roadmap policy errors, with publication conditional on a successful Mac quick.
Next verify the refreshed build, record the reports and check the exact combined tree.

## 2026-12-15 verification on the release tree

be4c366a5dcb21f8e9a2bc7fa5f31affb22e8e84, same site inputs as ab0ffeb11f.
Ran `python3 tools/site/build.py build --out "$BUILD_ROOT/merged"`, 9 languages,
1386 generated pages, 288 entries and 593 media files. Recorded the exact commands
in docs/evidence/site-theme-1215.json. Site check zero errors, Python 9/9 and
Chromium 42/42, including live data parity. Both theme tests also passed via
Playwright WebKit 27.2. Chromium header geometry passed across all languages at
320, 360, 375, 390, 428, 768, 1024 and 1440 CSS pixels. External font requests
were blocked in the browser fixture. No physical device or Firefox run.
The first page counter included old English redirects. Excluding redirect stubs
and pinned demos, all 1377 UI pages contain one theme control and one bootstrap
before stylesheets. No private local paths found in 2967 scanned inputs including
148 ZIP members. Real Chromium frames reviewed. No engine feature or format changes.
Mac quick in progress. Next check exact registry differences and the squash gate.

## 2026-12-15 readiness

9ae856f41ff2c1fa1e10754869d23cc3ab321768 records site evidence and the final feature scope.
`python3 tools/agents/check_feature.py docs/features/site-dark-theme.json --ready` and
`python3 tools/agents/audit_compliance.py --base 5d29655ded --format json` each report
203 errors. Standalone strict feature validation including Git provenance and exact
changed path coverage passed. Compared diagnostics against the 202 roadmap errors from
545f42b407 plus the engine-release-420 pending tests on 5d29655ded. Zero unapproved
errors. No policy checks changed. Next finish unfiltered Mac quick on the exact squash
and confirm Site deployment. Do not publish if quick fails or any new policy error appears.

## VOCE sync

Mac quick started on ab0ffeb11f63ef33b72d7d7218dc5ab8a2d9c993 with
`./run-tests.sh --quick --jobs 16 --ctest-jobs 3 --debug-info none --build-dir "$BUILD_ROOT/all-tests"`.
Only report, manifest and handoff records changed before CTest, on the local squash
950f9bf5c50aa46b16433f81ad6c89810520bb1e. Configure and build passed. Interrupted
CTest (exit 130) after 249 of 978 results, one skip, when main advanced. Not a pass.
Source merge cf440dd990621fed409330851e9700ede6a03fd4 incorporates b043f82304d744debfd36685035dafb44199b085.
The VOCE demo and site/manifest.json come from main. Regenerated the live lists with
both diary entries and the new demo pin. Site check passed, 289 entries. No C++ diff.
The earlier Site run failed on a demo digest, but origin/gh-pages now carries the
newly verified VOCE assets. Next rerun site tests, strict checks and the full quick gate.

Verification record e75d650a4c0899b213b9fc566a4f8da062a8e17e for edee9c71973bc8a7d7dbb16d14b2cda03a6c95a7.
Same site commands as above, see docs/evidence/site-theme-voce-1215.json. 289 entries,
594 media files, 9 locales, 1386 pages including redirects. Python 9/9, Chromium 42/42,
WebKit theme 2/2, 72/72 header dimensions and 1377 themed pages. Rescanned 2970 inputs
including 148 archive members, zero private paths. Next run unfiltered Mac quick
on this squash using the same build directory. The sole exceptions remain the
baseline 202 policy errors and engine-release-420.

## Mac quick on the VOCE candidate

Source ea642661a3b82d5fea0cd719974a4ae3f028b207 and local squash
6e37a7e485de41990a98a992ebea738bd3e4e650 have identical trees (668202c889f84d4020b060daf1d59b9d2a767280).
Strict checks found the same 203 approved registry errors only, 30 changed paths clean.
Mac quick with 16 compile jobs, 3 CTest jobs and debug info none configured and built.
Stopped after 551 results with tool_playtest's 3-second fake runner timeout. Both cases
passed separately with `python3 tools/playtest/test_playtest.py`. Unfiltered --quick
--no-build with four CTest jobs stopped after 415 results with collab_studio_tests
changedOnDisk(15000), which passed separately and in the next run. Unfiltered repeat
with three jobs completed in 2224.83 seconds: 970 passed, 7 skipped and only tool_playtest
failed with the same timeout. No changed tests or limits. Next repeat with two jobs
passed tool_playtest and the long suites but was interrupted when main changed engine
and test code. This candidate was never pushed.

## ECS main refresh

8adb60977dc05f38c6409211ea10a2e599aafd05 brings in main b2f7fd0500c8ef94b5a8862bcb57df956e436384.
No theme, feed, test or policy file in the feature scope changed. Regenerating the site
will include updated engine reference pages from main. Site check passed, 289 entries.
The isolated feature diff contains 30 paths and no engine source. Next run the full
Mac quick gate, validate provenance and verify the Site workflow on that exact tree.

Main sync 4eaf758ed01668a28f331df0237b7029ecca04a3 adds 0a9d123ee21e182fec6bcd09fd112b1d5e787e94 after the ECS update.
The only upstream delta is a comment in platform/android/template/app/src/main/AndroidManifest.xml.
No C++ or site inputs affected. Strict audit on prior squash 6eebdb89fc6dd2c55311c0460cb1506fcdc10e37
reported exactly the approved 203. Next confirm this updated tree with the complete Mac tests.

Pre-publication sync 93d12a4c168bdbf28d50514ae74856dc8a9bc780 on 4688a4fa80508a85bbd82b364200ba546cc6eee7.
Upstream repository cleanup only. No site or compiled code difference. Mac quick
configured and built with the ECS update, CTest started on c02c32f31ef2e2b3c7b9b1f069545ae8db1b13de.
The first attempt was interrupted after tool_playtest timed out again. The isolated
test and tool_playtest in the unfiltered --quick --no-build --ctest-jobs 2 repeat
passed. Full repeat still running at this checkpoint, not a green Mac gate.
Site check 289 entries and zero errors. Next verify main and Site publication status.

## Immediate website deployment

Owner explicitly requested immediate publication before completion of the Mac gate.
Push of 9171dfc60203ba7fd7ab30b632c982fd985db061 rejected as non-fast-forward.
bdb426c4a2793ed58109af976c348e86d66b47c0 merges main f849173574539eef6dbc89a689c47feb77d49e38.
Website source, tools and browser tests are unchanged. Rebuilt live data, 290 entries,
zero site check errors, nine Python tests pass in docs/evidence/site-theme-rml-1215.json.
New main adds rmlui-6-3 and rmlui-scroll-destruction pending checks to the previous
203 policy errors. Mac quick remains incomplete on the prior base and has not run
on RmlUi 6.3. Next check registry delta and Site deployment.

Roadmap refresh 2d3d2aa74cc76450dac5113fbe6c1a8c4e10a962 includes main d9ffc3519f094757fc2c117f57b02f3d025f00a0. Regenerated the live feed. Site check passed, 290 entries. UI and tests unchanged. Mac quick has no verified result. Next verify deployment.

Source 9f92f6395f21496f4c5b3fdfff63d1d69f410918 synchronized with f60abfa90bb2b041317cee841d5c96bbc7b51dd8. Unchanged website sources. Full site rebuilt with 290 entries and zero errors, 42 Chromium cases, 72 header dimensions and two WebKit cases passed. Privacy scan passed across 2976 inputs including 148 archive members. Last Mac quick log on the prior base ended after 116 tests when the build volume disconnected. No Mac success claim. Next check push and Pages.

Prepublication sync bd66dad5434907ad2b4c77116fec184f450e6927 with main 0d03acf6626a6a360a2c4eb050af8d91d58d54b6. Rebuilt live data, site check passed. The owner authorized immediate publication before completion of Mac quick and accepted existing main errors only if the website adds none. Compare both error sets before push and confirm deployment.
