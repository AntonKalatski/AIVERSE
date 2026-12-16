# Server report refresh in Studio

Implementation 635d2780a188ac40d76466e74fbfe65178a7057b. apps/studio-web/src/panels/DifficultyStudy.tsx adds a standard Studio checkbox and refresh button to the existing campaign section. Native dispatch remains balance_curve_study via studio.op. No device mappings added.

Verified in Chromium using Playwright and native StudioSession dispatch with the InputFlow bridge on macOS. Used the four-level setup and assumptions from docs/handoff/studio-html5/difficulty-study.md. In place of manual JSON, the test launched the compiled tests/meta/difficulty_report.cpp fixture against the actual saved game.json, published its output to the operator-selected file and enabled the server checkbox.

Two refreshes gave identical results. First level had 196 players in A and 204 in B. Under B the forecast for 1,000 starters gave 337.9 expected finishers and 5.7 minutes per starter. Inputs are synthetic. See docs/evidence/detail-curve-server.png at 580 × 890. Verified promotion and rollback at 260 × 860, panel content and scroll widths both 236 px. No React errors observed. Production build passed with a chunk-size warning, web tests passed 529, skipped 5, failed 0.

Next validate the packaged application in the merged-tree workflow and connect a game's own reporting host when deploying. No live service was involved.
