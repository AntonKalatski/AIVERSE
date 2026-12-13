# Public site layout and media popup — 2026-12-02

Branch `feature/aiv20261202_site_roadmap_layout`; base `5d4240976f0546ab8ee77604c9492119b03c201e`. Latest implementation `e711b4ac1640ad501ef27494e81522efcfc4174d`. Owner: build / public site. This is a layout and launch-path regression fix, not a new engine capability; no engine milestones, package data, release claims or pinned WebAssembly artifacts were changed.

## Changes

- `tools/site/render.py`: roadmap stations preserve count, status, ordering, tooltips and detail links. Full start/current/next captions live in a separate normal-flow grid; no absolute text at station positions. Catalog 3D uses the shared popup without expanding cards; model selection deep links and localized URL arguments remain.
- `site/style.css`: density-dependent marker footprints, wrapping captions and a one-column mobile layout. Removed the old expanded catalog card style. Shared popup adapts to viewport; close, reload and direct-link fallback remain available on mobile.
- `site/demo-player.js`: one native dialog for demos and catalog previews; explicit index.html links and directory routes, current-site resolution for official absolute links, query preservation, eager iframe, reload, fullscreen, direct tab, focus restoration, iframe disposal, same-origin 404/410 diagnostic, trusted frame message checks and nine locale strings. iframe load does not prove runtime initialization.
- `tests/site_web_demos.py`: added a regression check of roadmap markup in all nine locales, using actual system registry.
- `docs/features/site-roadmap-layout-fix.json`: scope and partial verification.

## Evidence and limits

- Read the actual main source and published gh-pages tree. Published Russian devlog links name all seven registered demos. Pages deployment run 46305844696 (2026-11-29) succeeded; its Git tree d8ac0fc72705313fbbe22d81749fe8473ea81ca9 contains all 28 demo index.html/index.js/index.wasm/index.data files. The catalog deploy workflow last succeeded on 2026-11-22 (run 45061012790). These establish files/deployment metadata, not successful runtime.
- The previous demo-link matcher omitted the actual explicit index.html order-upgrade route; the catalog used lazy inline iframes and expanded the grid. The separate underlying WebAssembly startup failure reported by the owner is not confirmed or diagnosed: live Pages URLs could not be opened from this environment.
- JavaScript parser check using the actual fetched code via V8 `new Function`: demo-player.js and CATALOG_JS PASS. Rechecked updated demo-player.js after current-site URL changes.
- Local Chromium fixture `/tmp/aiv_roadmap_probe.py`: copied changed CSS rules and synthetic roadmap markup, five rows with 1/2/35/60/100 markers, long Russian/German captions, widths 320/375/760/761/1024/1288/1920 px. PASS at all seven widths, no marker/text bounding-box overlap or caption overflow. This is a fixture, not the generated production site.
- Local Chromium fixture `/tmp/aiv_popup_ui.py`: copied popup handler and CSS, widths 320 and 1288 px. PASS for native dialog, explicit demo link/query, reload/one iframe, Escape, restored focus, catalog model query and close. External navigation and localhost HTTP were blocked by environment policy (ERR_BLOCKED_BY_ADMINISTRATOR), so actual iframe loading and WebGL/WASM runtime acceptance are NOT RUN. The fixture omitted other locale strings and the final current-site URL mapping; parser checked that change only.
- Full `python3 tests/site_web_demos.py`, `python3 tools/site/build.py check`, generated site build, actual deployed 3D/Web demos, Mac merged-tree quick gate and publish: NOT RUN. Repository checkout was not available (GitHub DNS blocked in container); source changes were committed via GitHub contents API. Do not mark the feature ready or claim the live site is fixed.

## Next

On the exact candidate, run `python3 tests/site_web_demos.py`, `python3 tools/site/build.py check`, and `python3 tools/site/build.py build --out $BUILD_VOLUME/AIVERSE-builds/site-roadmap-layout/site`. Use a real local HTTP server; test all seven demo routes and four package views (terrain/vegetation materials, rocks/trees) on a clean and repeat browser visit. Inspect network status, content type, JS/WASM/data requests and WebGL console; verify an actual rendered frame, interactions and model deep links. If a standalone viewer also fails, inspect the AIVERSE-PACKAGES pages workflow and the deployed viewer/ENGINE_COMMIT, rebuild and publish the verified viewer from a compatible engine commit. Record actual browser evidence, Mac quick gate and updated manifest before squash integration. MAIN integrator publishes the clean origin/main with `python3 tools/site/build.py publish`; do not edit gh-pages manually.

## Current-development audit and registry refresh — 2026-12-02

Site was last deployed 2026-11-29 from c38305b41, and main at 5d4240976 has no diary entries dated after 2026-11-29. Inspected MACRO branch 316f252cf and demo branch c94dabb7b; their December 2 work was missing from public entries. This refresh does not merge their engine code or mark any roadmap milestones done.

Data commit f13a024e4803c3568b2c3f90fc1ee2f43bae8954 adds MACRO as a flagship in development, four roadmap milestones, and three bilingual entries on adaptive sand, grass/root contact/light, and volumetric light optimization. Five original capture blobs were copied from demo branch c94dabb7b8733099782cf1b4448b01c9789a8fb5 without re-encoding. Cover proposal uses sunlight-review.jpg (JPEG header checked: 1280×720, approved false). Entries explicitly retain the unresolved fibre-depth regression, lack of Web acceptance and pending main integration. The source branch's native handoffs are linked; the site update itself does not rerun engine tests. The planetary snow GI milestone is in-progress based on 316f252cf, not a shipping claim.

No new dates or done claims for other active branches without verified evidence. Full site checker / publisher and merged-tree Mac gate still NOT RUN in this environment. Owner requested direct push/publication; do not mark any unrun checks as pass.
