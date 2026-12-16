# Roadmap acceptance · 2026-12-16

Local integration/tuning_compute_516. Scope registered in 87b9a09d3052dc3b58c86c592817f1adf063097d. Code and data tested at 1fb647dc5a7ebdd2d80edd909a7ac1088c847cd2, tree 89f555eba89bb885bcf6dbe98e0d5bfb8aad7c89, after synchronizing main cec3f65ba5. No changes to engine behavior, public APIs, save formats, validation rules or release dates.

## Reconciliation

Compared docs/devlog/systems.json and docs/agents/feature-policy.json with 6b607a1aa1aa26c4111514772690c7c143f30b6d using the repository roadmap_report. All 695 original records retained their complete values, including 650 dated deliveries. Of the 208 original errors, 206 referred to incomplete manifests for 205 dated deliveries. Those manifests now point to planned verification tasks under the same owner, with acceptanceOf linking to the historical milestone and displaySystem retained. They still have 863 not_run checks and one failed architecture check in aiverse-markup. See their individual notes before accepting anything. No assertion of device, CI or feature readiness follows from roadmap consistency.

The reflection milestone now has two verification tasks covering the Studio and MCP controls and the separate Metal benchmark. The XR initiative retains its 5.0.0 target. Its 15 features have individual partOf stages on the XR page. Neither split repeats a shipped release target. No default schedule for undated acceptance work. Of 378 mapped features, every link resolved uniquely. The same 57 previously unmapped manifests remain outside this mapping check.

## Verification

- docs/devlog/README.md describes the two relations. tools/site/render.py and site/live.js show two items per roadmap column and keep the remainder in a native disclosure. tests/site_web_demos.py exercises policy links, dates and presentation ownership. tests/site_live_parity.mjs compares static pages to live updates and checks item counts and keyboard disclosure in all nine locales.
- Python 3.12 site feed and build succeeded with 1386 pages, 294 devlog entries and 601 media files. The built-site check reported zero errors. All 10 Python site tests and all 42 Chromium cases passed. Captures in docs/evidence/roadmap-acceptance-desktop.png and docs/evidence/roadmap-acceptance-mobile.png show the local build and XR sections at 1440 and 390 CSS pixel viewport widths. No site publication or remote CI.
- The updated feed affects eight difficulty and PULSE manifests and the COLLAB test manifest. The first supplemental run timed out at the 300-second wrapper limit for the full difficulty trials. Ran the component commands directly on the same revision. The unchanged --full case passed in 378 seconds. All five COLLAB runs, native Meta snapshot for 400 players, 14 difficulty tests, 76 PULSE Python tests, three pipeline tests, adaptive policies, MCP registry, both Studio suites, 18 focused Release CTests, Metal checksums and catalog checks passed. See docs/evidence/roadmap-acceptance-mac.json and paired log for exact commands and results.
- The separate Mac quick gate reported a 240-second timeout in nav_sparse_hierarchy. Next finish that run, recheck navigation and verify strict compliance on the clean checkout. The previous green Mac gate predates the new main revision.

## Combined Mac result

On integration/tuning_compute_516 at bf91897ea7862b1160a4eb7c7815aa9270eda3a2 (tree e1a3ffbe1fb20e2f8fffa85d6f8287d28a0bbb34), origin/main remained cec3f65ba5. The first run on 1fb647dc5a7ebdd2d80edd909a7ac1088c847cd2 passed 983 cases with seven skips and one timeout in nav_sparse_hierarchy (navigation). The same binary passed separately in 172.10 seconds with its 240-second limit.

Repeated ./run-tests.sh --quick --build-dir "$BUILD_ROOT/merged-quick" --jobs 16 --ctest-jobs 4 on the combined tree without changing code, filters or timeouts. Debug x86_64 on macOS, configure and build passed, CTest 1740.07 seconds, exit 0. JUnit recorded 984 passes, zero failures and seven skips out of 991. nav_sparse_hierarchy passed in 196.21 seconds. All 23 tuning and Compute cases passed. Skips were museum_range_assets, video_clip_ops, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame.

Strict tools/agents/audit_compliance.py --base origin/main --format json and tools/agents/check_feature.py --ready on the 12 changed manifests both passed with zero errors. The 208 roadmap errors are resolved. Project-wide acceptance work remains tracked by the individual follow-ups. This commit updates only the handoff. No main integration, release or production publication. Next review the combined candidate for squash and keep future verification changes attached to their own policy links.
