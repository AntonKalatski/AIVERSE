# Studio • campaign study

Implementation 31c746fb09b9fe9b25b7d13740b4164fec41bb79. UI under apps/studio-web/src/panels in DifficultyStudy.tsx, DifficultyPanel.tsx, difficulty.ts and DifficultyPanel.css. Uses Studio widgets and the existing studio.op dispatch. No new physical actions. Native allowlist in apps/studio-native/StudioTools.h.

Verified the Russian Balance panel in Chromium with Playwright, native StudioSession dispatch and the InputFlow bridge on macOS. Used an isolated copy of the project and the following steps.

1. Save a four-level measured curve from 10% to 90%, with soft, medium and expert at 1, 4 and 9 losses out of 10. Change the draft endpoints to 5% and 55%. Start campaign_01 with a 50% B split.
2. Import examples/libraries/app/difficulty-study.json in First attempts. Select B, initial balance 6, cost 2, reward 1. Keep 1,000 players, 80% retry, three attempts and 90 seconds per attempt.
3. Observe 27.7 expected finishers and 5.4 minutes per starter. Inspect docs/evidence/detail-curve-study.png (580 × 890). These are synthetic inputs. At 260 × 860 the panel content and scroll widths both measured 236 px. Tables scroll inside the panel.
4. Promote B, verify the finish action and restore A. The repeated run had no React key warnings. The production web build passed with a chunk-size warning. Web tests passed 529, skipped 5 and failed 0.

Next run the full merged Studio smoke and release gates. This capture exercises the panel with the native session in a browser harness. It does not certify the full packaged application.
