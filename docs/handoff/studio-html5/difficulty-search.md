# Difficulty search in Studio 5.0

Tested e3a1b3373e912e364e6442ff9ff8a574b4cbce45 in Chromium on macOS with
the Balance component, native StudioSession dispatch and InputFlow. The
implementation is in apps/studio-web/src/panels/DifficultyPanel.tsx,
DifficultyProfiles.tsx, DifficultyPanel.css and difficulty.ts.

1. Open Bot calibration with the disposable symmetric hero fixture in
   tests/difficulty_curve_mcp.py. Choose hero level 1, comparison level 3,
   one seed, and parameter search with initial HP values 70 and 150.
   The eight matches gave 0/2 and 2/2 primary defeats, and 0/2 for the
   second level against the 150% opponent. Check the small sample warning,
   select level 10, save the plan and inspect its settings after reload.
   See docs/evidence/detail-curve-search.png. This is a functional check.
   Production calibration needs representative maps and unseen seeds.
2. Select Power. Enable the five metrics. Increase equipment from 100 to
   150 against reference 100. Verify power reaches 115% and a 15% loss
   target advances to 20% within the configured step.
3. Import examples/libraries/app/difficulty-search.json. The twelve-level
   illustrative data exercises all five measured heat categories. Select
   level 8. The target is 45%, observed losses are 49/100, and the level 3
   comparison gives 26/100. See docs/evidence/detail-curve-heatmap.png.
4. Panel content and viewport widths matched at 260 and 540 CSS pixels.
   The production web build passed with a Vite chunk size warning.
   The web suite passed 529 tests with no failures. Five collaboration
   tests skipped as AIVERSE_COLLAB_WEB_HOST was unset. Packaged Studio
   and other platforms were not verified in this stage.
