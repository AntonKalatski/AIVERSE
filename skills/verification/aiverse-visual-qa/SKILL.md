---
name: aiverse-visual-qa
description: Check every visual change in AIVERSE on real screenshots - editor view_screenshot, headless Xvfb client captures, before/after comparison, phone device profiles, quality levels.
---

# Visual QA

Rule: any visual change is looked at before it is called done. Compile-only checks are not visual QA.

1. Editor/MCP: `view_focus` on the subject -> `view_screenshot`; `view_lighting` / `view_postfx` for variants; `ui_preview` for screens.
2. Headless Linux client:
   `Xvfb :97 -screen 0 1280x800x24 &` then
   `DISPLAY=:97 AIVERSE_SHADOWS=medium AIVERSE_SCREENSHOT=/tmp/shot.ppm AIVERSE_EXIT_AFTER_FRAMES=300 <build>/AiverseGame --map 0 --spectate`
   (`AIVERSE_FAST_FORWARD=seconds` for a mid-match frame, `AIVERSE_SPLASH=off`).
   On a Mac or Windows PC someone is working at, every client / Studio window an agent starts must not take focus:
   `AIVERSE_NO_FOCUS=1` (the window opens, the person keeps typing in their app; ctest, `run-tests.sh`,
   `tools/renderbench/run.py` and Studio started by `aiversemcp` set it already). `AIVERSE_BACKGROUND=1` keeps a macOS
   capture off screen entirely. Studio takes `--no-focus` and passes it to the games it runs. Runs from an agent
   shell (`CLAUDECODE`, `CODEX_SANDBOX`, `CI`, `AIVERSE_AGENT`) default to no focus. macOS `open` drops the
   environment: run `<App>.app/Contents/MacOS/<App>` directly or `open -g --env AIVERSE_NO_FOCUS=1 <App>.app --args
   --no-focus`; web checks in headless Playwright, a real Safari only with `open -g -a Safari <url>`.
   Code: `engine/platform/WindowPresence.h`.
   Studio interface checks never bring Studio forward (no open_application from computer-use): `editor_ui {panel, view, model,
   choose}` opens a panel/dock tab, switches a view and picks dropdown options, poll `editor_ui_state` until `done`,
   then `view_screenshot`. Native dropdowns only through `editor_ui`; other clicks as background clicks
   (docs/agents/contracts/build-testing.md).
3. Before/after: the same camera, map, seed and frame count on both builds, then
   `python3 tools/visual/compare.py before.ppm after.ppm --diff diff.png [--threshold 16] [--max-ratio 0.001]` -
   changed pixel ratio, mean error, bounding box and a diff image (changes in red). Open the diff image and describe what changed in words.
4. Phones: `device_list` -> `device_set {device, orientation, safeArea: true}` -> `view_screenshot {window: game}` on a small phone, a tall phone and a tablet.
5. Quality levels: `AIVERSE_SHADOWS=off|low|medium|high`, `view_postfx {quality: low}` - weak devices must stay readable.
6. Reach it the way a player does: a screen previewed alone proves it exists, not that the game routes to it - start from the main menu (`play_start`, `play_command`).
7. Anything about time (an effect, a timer, a popup arriving) needs a strip: the same camera and seed at several ticks (`AIVERSE_FAST_FORWARD` or repeated shots during play). A still cannot show that it arrived late.
8. HUD and numbers: the value on screen equals the value in the simulation. Headless `scenario_run` and `match_run` prove rules and draw nothing.
9. Grade against the work's layer: grey screens - is it there and does it route; layout - does it fit every device profile; art - does it match the reference image.
10. Open every screenshot yourself before reporting; attach the important ones. Real engine renders only, no mockups. End the report with one line:
    `Looked: OBSERVED - <what was on screen> (<shot path>)`, `Looked: NOT VERIFIED - <why>` or `Looked: N/A - <why nothing is visible>`. Data that lands on a screen is never N/A.

Code: `tools/visual/compare.py` (tests `tools/visual/test_compare.py`, PPM and 8-bit PNG, no packages). No library target.
