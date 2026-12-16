# Hero level calibration in Studio

Implementation 9d0524baa03dd4f0df6b3eb89c0ad9e13a358d48.
Focused Chromium check on macOS with the Balance component, native
StudioSession driver, InputFlow and the disposable fixture in
tests/difficulty_curve_mcp.py. See docs/evidence/detail-curve-heroes.png.

1. Open Bot calibration. Choose Average and hero level 3. Check both starts.
   Each start shows 300 XP, level 1 to 3, 420 to 520 maximum HP and 4 armor.
2. Run six matches. All three candidates lost to the boosted profile on
   both starts, so the existing equal-rates warning blocks assigning a preset.
3. Clear the table, import examples/libraries/app/difficulty-profiles.json,
   save and reload. Selecting the stage starting at 9 restores Expert and level 3.
4. Inspected both 260 and 540 CSS pixel layouts. Neither panel overflowed
   horizontally. The first cold QA bridge incorrectly replied to one-way
   startup diagnostics. Reran with id 0 treated as a notification. No page errors.

The web build passed with the existing Vite chunk size warning.
527 tests passed, zero failed, five collaboration tests skipped because
AIVERSE_COLLAB_WEB_HOST was unset. Packaged Studio verification remains open.
