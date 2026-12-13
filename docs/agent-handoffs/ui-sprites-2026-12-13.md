# UI sprites • 2026-12-13

Game UI • `feature/aiv20261213_ui_sprites` • implementation `5f1fd4b725726ffe3c7c3dfacf3c4743cd6de2db`
from `2730b18d7faebebbece26c34e060b29d124e657a`. The 32 implementation paths are
enumerated in `docs/features/ui-sprites.json`. The worktree was isolated because
the original checkout had an unresolved devlog merge. No integration or publication.

## Delivered

- `tools/art2d/UiSprites.h`, `UiSprites.cpp`, `ui_sprites_main.cpp` and root CMake targets
  implement offline export for four finishes, optional accent and two scales. GPU-TWIN: exempt — bounded offline authoring of a fixed sprite set, never a runtime pass.
- `apps/editor/core/UiOps.cpp` exposes preview/create. `apps/studio-native/StudioTools.h`
  and the Branding tab in `apps/studio-web/src/panels` use the shared baker via studio.op.
  Version 1 JSON stores physical bounds and border, PNG carries alpha, RCSS sets
  display scale. Existing saves, maps, screens and client runtime are unchanged.
  Export requires an unused directory, rejects symlink parents in the project UI path
  and has no map Undo. The recipe covers a fixed selection of icons. Use a new folder
  for a variant and change the RML link. No prompt service or automatic screen layout.
- `examples/ui-sprites/index.html` compares the actual CLI outputs.
  Each kit uses the same class names. Load one sheet at a time.
  See `docs/ui-scripting.md` and `skills/ui/aiverse-game-screens/SKILL.md`.

## Verification

Mac x86_64 Debug, AppleClang, external build tree. Initial Studio configuration
needed a web bundle. The isolated web build initially lacked sibling editor JSON
and branding assets. Restoring the sibling inputs fixed both checks. A standalone
arm64 link against x86_64 artifacts failed. CMake supplied the matching architecture.
A first preview exposed nested JSON due to chaining Json::set. Separate assignments
and regression coverage fixed this. Empty inline fixture elements submitted only
nine patches until explicitly given block layout, as documented for screens.

- `cmake --build "$BUILD_ROOT" --target aiverse_ui_sprites aiverse_ui_sprite_tests aiversemcp aiverse_studio_session_tests`
  passed. `ctest --test-dir "$BUILD_ROOT" -R '^ui_sprites(_mcp)?$'` passed in two
  focused selections. `docs/evidence/ui-sprites-mac-1213.json` records the clean
  rerun at the implementation SHA. All eight style/scale combinations submitted
  19 textured draws through the real RmlUi parser to a recording render interface.
  Checked rects, resolution, borders, transparent edges, repeatability and invalid recipes.
- `python3 tools/mcp/audit_registry.py "$BUILD_ROOT/aiversemcp" --engine . --feature-manifest docs/features/ui-sprites.json`
  passed. Real stdio calls proved exact PNG preview parity, reopen, duplicate refusal,
  invalid arguments and symlink protection. `aiverse_studio_session_tests --ui-sprites`
  passed read-only preview, stale project rejection, creation and duplicate refusal.
- `npm run typecheck` and `npm run build` passed (Vite chunk size warning).
  `python3 -m unittest tools.studio.test_design_system tools.studio.test_web_bundle`
  ran 10 cases with 1 skip. Playwright Chrome checked gallery first load and reload,
  375 and 1100 px, all four selectors and an identical downloaded Relic PNG.
  A missing favicon was fixed. The Studio layout check used the real React panel
  with fixed preview responses from the exported sheets. Browser viewport width
  below the shell minimum clips the entire app. Retested with the dock itself
  constrained to 240 px inside an 800 px shell, all controls fit. The accompanying
  images show this isolated layout check, not a native WKWebView session.
- `python3 tools/skills/catalog.py check` passed 330 skills. Scoped strict audit passed.
  Full `python3 tools/skills/audit.py --strict` failed on the existing
  `modeling_undo` reference in the unrelated modeling skill.
- `cmake --build "$BUILD_ROOT" --target aiverse_studio` passed. Existing unused lambda capture and deprecated WKProcessPool warnings appeared.

## Next

Exercise the native window and capture an actual project before publishing.
Check phone rendering, non-Mac hosts and preview latency. Review the unrelated
modeling skill diagnostic with its owner. Run the strict feature check again,
sync the updated main and pass the merged-tree Mac quick suite before squash.
CI, merged-tree quick, site publication and hardware rendering NOT RUN.

## Stage 2 scope • 2026-12-13

Generate new coordinated designs in the existing baker from an optional seed.
Verify variation beyond tint, exact preview replay, existing presets, safe export
and use of the same native code in Studio, CLI, MCP and a local WebAssembly example.

## Stage 2 results • 2026-12-13

`feature/aiv20261213_ui_sprites` at `9cccaee2ba87fa1f7f2f82d0a1c160c55d753fdd`.
Synced origin/main `ec27ae693c` into the feature branch at `a9f79aa357fef2689dfb2be4cf909df0d11f964c`.
`docs/features/ui-sprites.json` lists the complete scope.

- `tools/art2d/UiSprites.h`, `UiSprites.cpp`, `ui_sprites_main.cpp` and
  `apps/editor/core/UiOps.cpp` now accept auto with an optional unsigned seed.
  Reuse the seed, accent override and scale for a matching export. A fresh seed
  drives palette, shape, surface, ornament and icon details. The 19 class names,
  scale and layout are unchanged. Version 1 JSON adds seed and design for auto only.
  No map, save, simulation, renderer or runtime changes. The default C++ recipe
  remains Candy. This procedural tool has a fixed icon vocabulary.
- `apps/studio-web/src/panels/UiSprites.tsx` and `UiSprites.css` start on auto.
  Preview and create use the same recipe. CLI and MCP usage is in
  `docs/ui-scripting.md` and `skills/ui/aiverse-game-screens/SKILL.md`.
  `examples/ui-sprites/build.sh`, `generator.cpp` and `generator.html`
  embed the same C++ baker in a portable offline example.
- Updated `docs/devlog/systems.json` and the feature manifest before implementation.
  Browser evidence lives in `docs/handoff/studio-html5/ui-sprites-2026-12-13.md`.

### Verification on macOS x86_64

- Built `aiverse_ui_sprites`, `aiverse_ui_sprite_tests`, `aiversemcp`,
  `aiverse_studio_session_tests` and `aiverse_studio` with CMake.
  `ctest --test-dir "$BUILD_ROOT" -R '^ui_sprites(_mcp)?$' --output-on-failure`
  passed 2/2. `aiverse_studio_session_tests --ui-sprites` passed. Tests in
  `tests/ui_sprites.cpp`, `tests/editor/ui_sprites_mcp.py` and
  `apps/studio-native/tests/StudioSessionTests.cpp` exercise RmlUi draws,
  transparent tile boundaries, shape diversity with one accent, replay across
  processes, invalid seeds and project isolation. Clean rerun recorded in
  `docs/evidence/ui-sprites-auto-mac-1213.json` and its log.
- CLI auto without seed and with 4294967295 succeeded. 4294967296 rejected.
  All four original 1× packs matched the committed examples byte for byte.
  `bash examples/ui-sprites/build.sh "$BUILD_ROOT/ui-example"` with Emscripten
  produced a single file. Chrome Playwright checked first load, reload, variations,
  locked color, manual seed and 2× export. PNG, RCSS and JSON downloads at seed 7
  matched native CLI files exactly. Narrow Apply button overflow and potential
  icon edge clipping were corrected before rerunning viewport and atlas checks.
- `npm run typecheck` and `npm run build` passed in the isolated Studio web copy.
  Vite reported large chunks. The native build produced deprecation warnings.
  Isolated React fixture checked mismatched preview, seed overflow and a successful
  preview. Actual WKWebView interaction NOT RUN.
- `python3 tools/mcp/audit_registry.py "$BUILD_ROOT/aiversemcp" --engine . --feature-manifest docs/features/ui-sprites.json`
  found both operations. `python3 tools/skills/catalog.py check` passed 330 skills.
  Scoped game screens strict audit passed. Full `python3 tools/skills/audit.py --strict`
  still fails on the unrelated modeling skill's unknown `modeling_undo` tool.

### Next

Check New style and project export in a native Studio window. Capture that
workflow and check preview latency, other hosts and device screens. CI,
merged-tree Mac quick and publication NOT RUN on this local feature branch.
A separate checkout already had an unresolved devlog merge and was left intact.
Before main, sync again, complete readiness and merged-tree gates, then squash.

## Stage 3 scope • 2026-12-13

Add four rows of stylized resources to the shared exporter. Keep the 19 original
tiles and their coordinates. Offer a choice of 10 or 50 icons in Studio and the
offline example. Verify export, seed replay, sprite bounds and RmlUi use.

Scope extension before implementation. Add two original illustrated art directions
to the same generator, including controls, slots, bars and resource icons.
Verify embedded artwork on the native and WebAssembly paths.

Further scope extension. Replace the two prototype controls with 100 distinct
selectable illustrated designs across 20 frame families. Keep the color seed
independent from the selected motif. Verify all IDs and provide a gallery.

## Stage 3 results • 2026-12-13

`feature/aiv20261213_ui_sprites` at `9f7e7b06a999b9e1ee05b2abec2ce072886d23f2`
on `d1f4a65738b101d140158d63f03f1d76fb38fef1`. Synced with `ec27ae693c`
at stage start. See `docs/features/ui-sprites.json` for the full file list.

- `tools/art2d/UiSprites.h`, `UiSprites.cpp`, `UiPaint.h`, `UiPaint.cpp`,
  `ui_sprites_main.cpp`, `EmbedArt.cmake`, `artwork.md`, the six adjacent PNGs
  and root CMake embed 100 illustrated designs in four collections. Each five
  share a frame. Resource artwork is shared. Variant and palette are independent.
  Replaced two preliminary control designs after scope expansion. Alpha threshold
  100 merged adjacent alien buttons. Checked the actual component counts at 190.
  Long bars now keep separate cap and center slices. GPU-TWIN: exempt — bounded
  offline preparation of fixed source sheets, no renderer or simulation changes.
- The CLI and MCP still default to 10 icons. Studio and the offline example default
  to 50. Version 1 JSON adds expanded and variant when relevant. Existing 19 tiles
  keep their names and coordinates. Existing saves, maps and screens are unchanged.
  `apps/editor/core/UiOps.cpp` and `apps/studio-web/src/panels/UiSprites.tsx` use the
  same baker. See `docs/ui-scripting.md` and `skills/ui/aiverse-game-screens/SKILL.md`.
  `examples/ui-sprites/build.sh`, `generator.cpp` and `generator.html` provide the
  standalone gallery. `docs/devlog/systems.json` remains in progress.

### Verification

- macOS x86_64 Debug. Built `aiverse_ui_sprites`, `aiverse_ui_sprite_tests`,
  `aiversemcp`, `aiverse_studio_session_tests` and `aiverse_studio`.
  `ctest --test-dir "$BUILD_ROOT" -R '^ui_sprites(_mcp)?$' --output-on-failure`
  passed twice (2/2). Real RmlUi draws, all 100 gallery buttons, 20 frame groups,
  basic cell preservation, 1× and 2×, stdio export and invalid option rejection
  covered by `tests/ui_sprites.cpp` and `tests/editor/ui_sprites_mcp.py`.
  `aiverse_studio_session_tests --ui-sprites` passed variant 100 at the maximum seed
  in `apps/studio-native/tests/StudioSessionTests.cpp`. Clean rerun in
  `docs/evidence/ui-sprites-art-mac-1213.json` and corresponding log.
- Exported all 100 variants at 1× with seed equal to variant using
  `aiverse_ui_sprites illustrated "$OUT" 1 - "$N" "$N" --expanded`.
  Verified 100 distinct accent colors and PNG hashes, 59 entries per sheet and
  ZIP integrity for all 300 files. The archive is a local deliverable.
- `bash examples/ui-sprites/build.sh "$BUILD_ROOT/ui-example"` with Emscripten
  built a 24.9 MB standalone HTML. Chrome Playwright checked first load, reload,
  illustrated designs 1, 26, 100, palette change, color lock, 10 and 50 icons,
  auto, individual crystal PNG and 2× at 375 px. Variant 26 PNG, RCSS and JSON
  matched native CLI bytes. `npm run typecheck` and `npm run build` passed in the
  isolated web copy, with Vite chunk warnings. Studio panel checked in Chrome with
  fixture data, see `docs/handoff/studio-html5/ui-sprites-2026-12-13.md`.
- `python3 tools/mcp/audit_registry.py "$BUILD_ROOT/aiversemcp" --engine . --feature-manifest docs/features/ui-sprites.json`
  found both operations. `python3 tools/skills/catalog.py check` (330 skills)
  and scoped strict skill audit passed. See stage 2 for the unrelated full audit issue.

### Next

Check actual project export through native WKWebView, measure initial decoding,
memory and preview latency on target hosts. Embedded PNGs increase host binary
size. CI, hardware, non-Mac hosts, merged-tree Mac quick and publication NOT RUN.
Main advanced during verification, including Studio work. Sync again and recheck
integration before readiness, merged-tree checks and eventual squash.

## Stage 4 scope • 2026-12-13

Split illustrated frames and buttons into reusable parts. Resize and tint
independently, support checkboxes, radio buttons, switches, sliders, progress
and a project button set with 16 roles and four states. Keep plain recipes
compatible. Verify component layout, part export, browser, Studio and MCP.
Include Modern and Flat styles in the same control and atlas workflows.
Add a UI constructor workflow that asks for a style and prepares ten numbered options before export.
Extend the shared UI engine with runtime RCSS patch rendering. Share the
tiling policy with the baker and test the actual geometry under resize.
Keep existing ninepatch sheets working.

## Stage 4 implementation and checks • 2026-12-13

Commit `bb57dd4d2015be7412d0bb1fed27de2e99cc307b` on
`feature/aiv20261213_ui_sprites` after sync at `050cb71e70191dffa6b615c7f3071dd91abc4e6d`.
The feature manifest enumerates the paths. The original checkout's existing
devlog conflict is untouched.

- `engine/ui/UiPatch.h`, `UiPatch.cpp`, `UiLayer.cpp` and root CMake add a
  registered RCSS decorator. Both layout and axis policy are shared with the
  baker. Fixed corner and optional ornament spans, a separate fill sample,
  stretch, repeat, round, mirror and a hidden center use one cached mesh.
  Existing ninepatch and the vendored library are unchanged.
- `tools/art2d/UiControls.{h,cpp}`, `UiSprites.{h,cpp}` and `ui_sprites_main.cpp`
  bake hand-painted or procedural parts, Modern and Flat, optional material
  colors, transparent frames, individual controls and 16 × 4 button states.
  Dynamic frame/button packs include patch.png. The PNG preview is independent.
- `apps/editor/core/UiOps.cpp`, Studio's `panels/UiSprites.tsx` and CSS and
  `examples/ui-sprites/generator.{html,cpp}` expose control options.
  The standalone Emscripten build includes ZIP creation. See
  `docs/handoff/studio-html5/ui-sprites-2026-12-13.md` for screenshots and limits.
- `skills/ui/aiverse-ui-constructor/`, the screen skill, skill catalog and
  `docs/ui-scripting.md` cover ten-choice exploration, selection, exports and RCSS.
  Registered in the project and installed locally. Verified matching skill
  and script. Generated ten Modern and ten Flat palettes with review seed 42.

### Evidence

- Built `aiverse_ui`, `aiverse_ui_sprites`, `aiverse_ui_sprite_tests`, `aiversemcp`,
  `aiverse_studio_session_tests` and `aiverse_studio` on Mac. Final CTest
  `^(ui_sprites(_mcp)?|ui_constructor_review)$` passed 3/3 in 53.34 s.
  See `docs/evidence/ui-sprites-controls-mac-1213.json` and its log for the
  clean rerun. `tests/ui_sprites.cpp` captures the submitted RmlUi geometry at
  widths 713, 945 and 21 and checks UVs, covered area, 2× and cache reuse.
  `tests/ui_controls.inc` checks sizes through 4096 px, tints, parts and states.
  `tests/editor/ui_sprites_mcp.py` checks exported PNGs, modes and rejection.
  `tests/ui_constructor.py` verifies ten distinct choices and no overwrite.
- Catalog check passed (331 skills), both scoped strict audits returned zero
  warnings and errors. The first combined audit used invalid CLI syntax and
  was rerun separately. Registry audit found both operations.
- Initial preview inspection exposed a hard tint boundary on painted buttons.
  Replaced it with a blended material mask and used a quieter interior on frames.
  Rebuilt and inspected the results. Native CLI produced 42 sample packs with
  650 files. Verified archive CRCs and scanned exports and changes for local paths.

### Next

Check the native WKWebView and real GPU device output, measure host memory and
latency, test non-Mac targets, sync the newer main and run merged-tree Mac quick
before integration. CI, site publication and main squash NOT RUN.

## Integration scope • 2026-12-13

Sync main, apply the chosen recipe in the constructor skill, verify the runtime
on Metal and the host workflows, prepare site documentation, release the feature
through the merged-tree Mac quick gate and check the Site publication.

## Integration check • 2026-12-13

Branch `feature/aiv20261213_ui_sprites`, implementation
`b02083103990d90d9aeb8e5542079d3d26c709cd` synchronized through
`e63980c15e`. Preserved both new feature policies when resolving the
registry and regenerated the shared site feed after the next sync.

- Updated `skills/ui/aiverse-ui-constructor/SKILL.md` and the installed copy
  with selected recipe reuse, RCSS, parts and button states. The scoped
  strict audits, skill validator, 331-skill catalog and the two host review
  tests passed. Replayed choice one from batch 42 for fantasy, sci-fi,
  auto, Modern and Flat on arm64. All five PNG digests matched.
- Added the working `examples/ui-sprites/patches.rml`, bilingual guides under
  `docs/{en,ru}/ui-scripting.md` and a matching `site/docs.json` entry.
  Updated the UI roadmap and `docs/devlog/entries/2026-12-13-ui-sprite-constructor.json`
  with four real screenshots and `docs/devlog/live/`. The initial article
  referenced internal notes. Replaced those links with identical public
  media. Site feed/check passed (239 entries). Local build generated 810
  pages in nine languages. Verified the RU and EN links and media.
- Rebuilt the x86_64 Mac client, Studio, session test and host tools.
  Ran `tools/agents/evidence.py` on the clean implementation. See
  `docs/evidence/ui-sprites-integration-mac-1213.json` and its log.
  All focused checks passed, including registry audit, UI sprites, MCP,
  StudioSession, CLI review, skills, site, layer and contract checks.
  First draft of the comparison screen used inline divs. Corrected its
  layout to block and inline-block before capture. The 1440 × 854 Metal
  comparison had zero failed pipelines and reproduced the same pixels
  after rebuild. The capture is `docs/handoff/studio-html5/ui-sprites-metal.png`.
- Compiled the CLI on Apple Silicon with clang++ -arch arm64 -O2 using the
  same source set and embedded artwork as the standalone generator.
  RGBA comparisons with the x86_64 debug bake of illustrated variant/seed 1
  gave maximum channel error 1/255 for sprites.png and patch.png.
  JSON and RCSS identical. Under build load, five cold CLI launches per
  case including PNG exports took 183–222 ms (median 207) for the frame
  and 574–710 ms (median 604) for the full button set. The test process
  recorded 113 MiB peak child RSS. These are authoring costs.
- The automated host run initially lacked the new background flags.
  Native-window interaction, final Mac quick and live site checks are
  pending. CI NOT RUN. Windows, Linux and physical phones not exercised.
  Next prepare the verified offline builder as a browser demo and check
  the combined tree before squash. No save format changes.

## Website demo scope • 2026-12-13

Pin the reviewed standalone constructor to the website and link it on the
UI system page and in the bilingual entry. Keep the executable bytes on the
site branch only. Re-run the clean checks for this exact revision.

## Website demo implementation • 2026-12-13

Commit `79b006a14225425799164990d5a2f458514adfe1` on
`feature/aiv20261213_ui_sprites`. Rerun recorded in
`docs/evidence/ui-sprites-web-mac-1213.json` and the matching log.

- `demos/ui-sprites/build.sh` packages the standalone generator and the
  standard third-party notices. Rebuilt it with Emscripten. HTML and notices
  matched the tested standalone build byte for byte. `site/manifest.json`
  pins both files. `tools/site/render.py` uses the system's optional demo
  slug and localized button label. The UI system page and news link to the
  builder. No code change to the authoring or runtime API.
- `python3 tools/site/build.py feed`, `check` and
  `build --demo-root "$DEMO_ROOT" --out "$SITE_BUILD"` passed. Verified
  English and Russian output links. In Chrome tested the staged versioned
  page, cold load, reload and navigation from the Russian UI page. Downloaded
  and CRC-checked 21 files from a mixed-mode frame and 67 from Modern buttons.
  First deployment needs the verified files supplied via `--demo-root`.
  Later builds load the pinned bytes from the published site.
- Native Mac Studio validation is detailed in
  `docs/handoff/studio-html5/ui-sprites-2026-12-13.md`. The updated Mac
  Studio target also rebuilt after the second upstream window change.
- Next run Mac quick on the exact combined tree. Record the test SHA and
  count in the squash message. CI and live deployment pending the main push.

## Catalog correction scope • 2026-12-13

The initial unfiltered Mac quick run at 3b86150e8fa767615804a266ba20de120a770516
reported a missing catalog record for the explicit UI layout exemption.
Register the bounded setup work with the existing compute table and verify
the profiler and policy consumers before repeating the entire gate.

## Compute catalog and main integration • 2026-12-13

- Initial unfiltered Mac quick at `3b86150e8fa767615804a266ba20de120a770516`
  discovered the missing registration in `compute_twin_catalog`.
  933 tests, 926 passed, six skipped and this one failure. UI owner fixed it
  in `4d186f91c15cd8ddab34491e24a5de0ccd7c21ed`.
- Reviewed the single new `ui.patch_layout` row in
  `engine/compute/ComputeTwinCatalog.h` for `engine/ui/UiPatch.h`. It
  records the existing exemption for bounded UI drawing setup. No signature,
  check type, skill, MCP operation or Studio interface of the compute
  profiler changed. Rebuilt and ran compute_profile, compute_policy and
  compute_twin_catalog on Mac. All three passed.
- `docs/evidence/ui-sprites-catalog-mac-1213.json` and matching log record
  the clean rerun for UI, including both CLI architectures, StudioSession,
  live MCP, skills, site checks and pixel-identical Metal capture.
  `docs/features/ui-sprites.json` points to the new report.
- Integration exception explicitly approved by the project owner subject
  to successful UI checks and a clean full Mac quick rerun. Global
  `--ready` reports the same 161 roadmap diagnostics as main
  `e63980c15e`. Strict compliance also requests a compute-profiler
  manifest change for this data row because it tracks the entire header.
  Keep that unfinished feature's status and the policy intact. Neither
  global check is green. The UI manifest is independently validated with
  Git evidence. No blanket waiver for future changes.
- Next run Mac quick on the exact combined tree. Record the tested tip,
  counts and exception in the squash message. Verify the Site workflow
  and first upload of the pinned demo after pushing main.

## Integrated skill catalog and site • 2026-12-13

- Commit `95961c1b79294673798ab16b3d3d7445a2c071f1` synchronizes
  `feature/aiv20261213_ui_sprites` with `4950f7a6ca44c634924026aa859c4e57cd88157f`.
  Six upstream commits arrived before the second quick run. Preserved
  the new skill summary logic in `tools/skills/catalog.py`, main policy
  entries and roadmap updates. Regenerated `docs/devlog/live/site.json`
  from the merged sources with `python3 tools/site/build.py feed`.
- `docs/evidence/ui-sprites-integrated-mac-1213.json` and matching log
  verify the updated integration. The catalog and its short list checks,
  native UI, CLI, StudioSession, MCP, Metal capture, site checks and compute
  tests passed. `docs/features/ui-sprites.json` references the clean rerun.
  No change to native UI code or pinned web demo bytes.
- The same exception as above applies. Roadmap baseline and catalog API
  diagnostics rechecked against this new main. The four newly landed
  upstream manifests bring its roadmap baseline from 161 to 165. The UI
  evidence on 4d186f91c1 became stale for two files on sync, so reran
  instead of reusing it. Next, run unfiltered Mac
  quick on this combined tree and verify Pages after the squash.

## Paged devlog integration • 2026-12-13

- Mac `./run-tests.sh --quick` on
  `8dc5387be51741e022983e9d658da39667ab9488` was green. 927 passed, 6
  skipped, no failures across 933 tests in 821.81 s. Skips were
  museum_range_assets, material_technique_frame, model_triplanar_frame,
  prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame.
  The three UI sprite tests and the corrected compute_twin_catalog passed.
- Upstream site-only change `b11e575f5d22a478f6aa0d5f8808aafbdb873147`
  landed during testing. Integration commit
  `12688a46c40452bb697cde8ddbb7287f5509294f` on
  `feature/aiv20261213_ui_sprites` uses the daily file
  `docs/devlog/live/entries/2026-12-13.json` in the UI feature manifest,
  and refreshes the generated feed from both sets of sources. No compiled
  file changed. Built the site with the pinned demo, checked the UI links
  and ran `node tests/site_live_parity.mjs "$SITE_BUILD"` in Chromium. All nine languages, pagination, search, entry links and the fallback passed.
- Fresh clean report `docs/evidence/ui-sprites-paged-mac-1213.json` and
  matching log cover the UI and updated site checks. See
  `docs/features/ui-sprites.json`. Same audit exception as above.
  Next run the unfiltered Mac quick suite again on the final combined
  tree, reusing the Debug build. Include final results in the squash
  message and confirm live publication.

## GL capture sync • 2026-12-13

- Unfiltered Mac quick (Debug reuse) at
  `90c5a447da81bdf5a4be362302fc80ebfd19fb5d` passed. 927 passed,
  6 skipped, 0 failed out of 933. No other failures since the initial
  missing catalog row. The UI manifest passed with verified Git evidence.
- Synced `85c083d7fcec2294fb5bcc9c9770ba3d5aac4994` in
  `84bdc3067addaf2d61fb993665588193de2b6523` on
  `feature/aiv20261213_ui_sprites`. Only upstream file changed was
  `engine/gfx/gl/GfxGL.cpp`. UI sources, APIs, serialization, site and
  evidence scope unchanged. Manifest check passed again after syncing.
- Next rebuild and run the entire Mac quick suite on the exact combined
  tree, record counts and SHA in the squash, then verify Site and the
  live demo. Same roadmap and catalog review as above.
