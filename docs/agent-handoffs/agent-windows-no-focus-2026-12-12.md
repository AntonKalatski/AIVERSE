# Agent test windows without focus — stage 1 (2026-12-12, target 4.1.0)

Owner area: build / platform windows. Branch `claude/project-thread-kcl8fw`. Manifest
`docs/features/agent-windows-no-focus.json`, roadmap `agents / agent-windows-no-focus` (in-progress).

## Goal

When an agent starts a game, client, tool or Studio on a Mac or a Windows PC (ctest, smoke runs, screenshots, MARKUP,
play tests), the window opens and is visible, but the person working at that computer keeps keyboard focus.

## What changed

- `engine/platform/WindowPresence.h` (new, pure): `WindowPresence {Foreground, NoFocus, Background}` from
  `AIVERSE_NO_FOCUS` / `AIVERSE_BACKGROUND` (Background wins), `--no-focus` / `--background` arguments, `windowTakesFocus`.
- macOS `PlatformMac.mm`: the old static `AIVERSE_BACKGROUND` check now reads `WindowPresence`. NoFocus: Accessory
  activation policy (no Dock icon, never activates itself), `orderFrontRegardless` (visible in front, not key), no
  `activateIgnoringOtherApps`, `[NSApp deactivate]` if Launch Services activated it, window modes not applied at start
  (the person may still toggle fullscreen). Background unchanged (off screen, behind everything, no input).
- Windows `PlatformWin32.cpp`: NoFocus/Background show with `SW_SHOWNOACTIVATE` and skip maximized / fullscreen at
  start; Background adds `WS_EX_NOACTIVATE` (never activates, even on a click). Not off screen on Windows.
- Linux `PlatformLinux.cpp`: `_NET_WM_USER_TIME` 0 before map; Background also sets WM_HINTS input False.
- Studio (mac / win / linux): `--no-focus` / `--background` set the environment variable for Studio and every game it
  starts; the main window is shown without activation (mac `orderFrontRegardless`, win `SW_SHOWNOACTIVATE`, linux
  `gtk_window_set_focus_on_map FALSE`). Windows floating windows activate only when Studio already owns the
  foreground (MCP-opened ones no longer take it).
- `tools/mcp/main.cpp`: the editor it starts gets `AIVERSE_NO_FOCUS=1` unless `--focus` or an explicit
  `AIVERSE_NO_FOCUS` is set.
- Defaults: end of `CMakeLists.txt` appends `AIVERSE_NO_FOCUS=1` to every registered test in every directory (870 of
  870 in a Linux configure); `run-tests.sh` exports it; `tools/renderbench/run.py` and the Unity UI import render test
  set it by default.
- Docs: `docs/game-format.md`, `docs/ru/game-format.md`, `docs/agents/contracts/build-testing.md` (new rule "Agent runs
  never take focus"); skill `skills/verification/aiverse-visual-qa/SKILL.md`.
- Test: `window_presence_no_focus_and_background` in `tests/tests_editor.cpp` (aiverse_tests).

## Evidence (stage 1, Linux cloud)

- `cmake -S . -B <tmp> -G Ninja -DCMAKE_BUILD_TYPE=Debug`: configure OK; every CTestTestfile line has
  `AIVERSE_NO_FOCUS=1` (root 819/819, subdirectories 51/51).
- Compiled with `-Wall -Wextra -Wpedantic` without warnings: `PlatformLinux.cpp`, `tools/mcp/main.cpp`,
  `tests/tests_editor.cpp`.
- macOS `.mm` and Windows `.cpp` paths: NOT compiled here (no Apple / MSVC toolchain). Windows: CI. Mac: Mac session.

## Next

1. Mac: build `aiverse_client` and AiverseStudio, launch with `AIVERSE_NO_FOCUS=1` while another app is focused; the
   window must appear, the other app stays active; Mac quick gate on the merged tree.
2. Windows CI green (`PlatformWin32.cpp`, Studio `win/Main.cpp`).
3. On landing: roadmap item done, devlog entry, `python3 tools/site/build.py feed`.

## Stage 2 — landing (2026-12-13)

User reported background agent test windows keep stealing focus; landed under the standing "land without asking" rule.
PR #497 CI on b4b16ca6: Windows MSVC, Linux x64 gcc/clang, arm64 gcc build engine + MCP; failing tests `compute_policy`
(also fails on main locally), `release_tools` (portable paths), `modeling_curves` (arm64, main), `render_model_parallel_jobs`
(Windows), `rt_reflections_vulkan` (llvmpipe timeout) are outside this diff (analysis in PR comments). Devlog entry
`docs/devlog/entries/2026-12-13-agent-windows-no-focus.json`, roadmap done, feed regenerated. Still open: Mac check
(window appears, other app stays active; Studio `--no-focus`; quick gate) through the Mac session.

## Stage 3 — Studio macOS floating windows (2026-12-13)

Mac check on main 1efd61bd: AiverseGame with AIVERSE_NO_FOCUS=1 keeps focus in the other app (UIElement, window on
screen). Studio `--no-focus` became frontmost 3/3 runs (4, 11, 22 s) with an extra 260x204 window: restored floating
panels, the project-reopen path and the preview package window still called makeKeyAndOrderFront, which activates a
Regular app. Fix: `apps/studio-native/mac/StudioWindowPresence.h` `studioPresentWindow` (orderFrontRegardless without
focus until the person activates Studio) used at every makeKeyAndOrderFront in Main.mm and StudioPreviewPackageWindow.h.
Not compiled in the cloud (no Apple toolchain); Mac rerun requested.

## Stage 4 — Studio startup alert (2026-12-13)

Mac rerun on d9430e52: 2/3 clean; in one run an untitled 260x204 window (NSAlert size) appeared before the main window
and activated Studio; in two runs the main window did not open within 25 s. Studio did not set
`NSTreatUnknownArgumentsAsOpen NO` (the game platform does), so AppKit could hand arguments to `openFiles`, whose
"Could not open project" `runModal` alert activates the app and blocks launch. Fix in `apps/studio-native/mac/Main.mm`:
register the default before `NSApplication`, and without focus log open failures to stderr instead of a modal alert.

## Mac acceptance (2026-12-13)

Mac session on main 9f22461b (CMake 3.27 configures): Studio `--no-focus` 3/3 runs, frontmost app polled every 0.25 s,
focus never changed, the 260x204 alert is gone, the main window opens every time; AiverseGame with AIVERSE_NO_FOCUS=1
passed earlier (UIElement, window on screen). Remaining: Windows Studio compile (not built by CI).

## Stage 5 — agent shells default to no focus (2026-12-14)

User: the focus fix "does not work" — Studio and Safari windows of agents took the foreground on the Mac. Cause: the mode
depended on each agent setting AIVERSE_NO_FOCUS / --no-focus, and macOS `open` starts apps with a fresh environment.
`WindowPresence.h` now treats runs with CLAUDECODE / CODEX_SANDBOX / CI / GITHUB_ACTIONS / AIVERSE_AGENT as NoFocus
unless AIVERSE_NO_FOCUS is set explicitly ("0" = foreground). Rules (build-testing contract, visual QA skill, game format)
say: start the bundle's executable or `open -g --env AIVERSE_NO_FOCUS=1`, Safari only with `open -g -a Safari`, web
checks in headless Playwright. Unit test extended (header-only check passes with g++ -std=c++20 -Wall -Wextra).
Open: why an agent-started Studio showed no window (needs the Mac command line used).
