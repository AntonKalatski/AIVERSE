# Balance panel checks on macOS

Implementation b3eda33c7d0c66c614a43f51333ef4b5ce3e814d.
Open Balance → Difficulty. The tested view is
apps/studio-web/src/panels/DifficultyPanel.tsx with the shared Studio styles,
native StudioSession operations and InputFlow gesture adapter. The test runs
the component in Chromium with a disposable copy of Skirmish.

1. Choose Boss peaks and 21 levels. Apply the template. Choose Smart and
   Novice. Compute two steps. The first step changes 10% to 5.8% with
   hint and resource intents. Save targets and verify empty assignments.
   Reload and verify the curve selection and policy. Ranked preview shows
   matchmaking only. See docs/evidence/detail-curve-adaptive.png.
2. Select the expert in Bot calibration. Run one six-match series.
   The paired results are all one loss in two. Inspect the warning and
   disabled project application in docs/evidence/detail-curve-trials.png.
   Clear measurements and undo. A separate probe injected a changed revision
   in the second trial reply and verified that no mixed samples appeared.
3. Measured content widths at 260 and 540 CSS pixels matched the viewport.
   Rechecked drawing, undo/redo, save, range conversion and reload with
   the native input adapter. The production web build passed with a Vite
   chunk size warning. Of 531 web tests, 526 passed and five collaboration
   cases skipped because AIVERSE_COLLAB_WEB_HOST was unset.

This was focused Mac component verification. A packaged Studio run and
merged-tree quick gate are outstanding. No external deployment.
