# Studio UI checks in the background — handoff 2026-12-14

Owner: studio / agents. Branch `claude/project-thread-29mvdf`. Roadmap `agents/studio-background-ui-checks` (4.2.0).
Manifest: `docs/features/studio-background-ui-checks.json`.

## Problem

A Mac agent checking Studio through computer-use had to bring Studio to the front and take the user's focus.
In the background buttons, list rows and scrolling worked, but dock tabs (Modeling, Plugin Manager) and native
dropdowns did not.

Cause of the dock tabs: in the native host, a tab press goes through InputFlow panel input
(`useDockDrag.beginDrag` → `PanelInput.captureWidget` → `studio.panelInput`). The macOS shell reports a WebView as
focused only when its window is key, so `StudioPanelInputHost::handle` answered `focused:false` and cancelled the
gesture: no `select`, no tab switch. Same for splitters and Workbench drags. Native `<select>` menus are AppKit
popups that a background click does not open.

## What changed

- MCP `editor_ui {panel?, view?, model?, choose?:[{label,value}]}` (linked op; host `StudioHost.cpp`, listed in
  `Workspace.cpp`). Validates the panel against the live inventory (old ids migrated by `currentPanelId`, shared
  with `editor_window`), sends `ui.automation {request,...}` to every WebView and returns the request number.
- `apps/studio-web/src/uiAutomation.ts`: the window that owns the panel (main unless a floating window holds it)
  opens/activates it, presses the view toggle (`role=tab` or `button[aria-pressed]` by accessible name), chooses
  the `Model`/`Model asset` dropdown for `model` and any dropdown by accessible name for `choose` (option by value,
  then visible text; React-controlled via native setter + change event), waits up to 5 s per step, then reports
  through `studio.uiAutomation` with all visible dropdowns (options) and view toggles of the panel.
- MCP `editor_ui_state`: the last report (`done`, `ok`, `error`, `window`, `applied`, `controls`).
- macOS (`mac/Main.mm`): `StudioFileDropWebView acceptsFirstMouse` = YES; mouseDown/mouseUp feed
  `StudioBackgroundPointer` (new header). A gesture that started while the window was not key keeps its WebView
  focused for host messages while held (max 30 s) and 0.75 s after release. Foreground gestures are unchanged and
  still cancel on focus loss.
- Agent rule: `docs/agents/contracts/build-testing.md` (Studio UI checks in the background), visual QA skill,
  aiversemcp instructions.

## Tests actually run (Linux cloud container)

- `npx tsc --noEmit` (apps/studio-web): pass.
- `npm run test:shell` 100/100 pass (includes new `tests/uiAutomation.test.mjs`), `npm run test:dock` 96/96 pass.
- `studio_background_pointer` test compiled with `g++ -std=c++20 -Wall -Wextra -Werror` and run: pass.
- Playwright against the Vite browser preview, injecting `ui.automation`: Modeling opened, Graph ↔ Workbench
  switched, `choose Licence=CC0-1.0` applied and kept by React, unknown panel and missing option reported as
  errors, Plugin Manager tab opened.
- `aiversemcp` built (Ninja, Release); `tools/mcp/audit_registry.py` passes and `tools/list` contains `editor_ui` and
  `editor_ui_state`. `StudioHost.cpp` passes
  `g++ -fsyntax-only -Wall` (Linux Studio target is not configured in the container).

## Not run

- macOS Studio build and a real background click on the dock tabs (Main.mm never compiles in the cloud).
- Mac quick gate on the merged tree.
- Windows / Linux Studio: their shells still use the key-window rule for background gestures.

## Next

1. Mac: build Studio, start it with `--no-focus`, background-click a dock tab (Modeling, Plugin Manager), a
   splitter and a Workbench orbit; then `editor_ui {panel:"modeling", view:"Workbench", model:"<name>"}` +
   `editor_ui_state` + `view_screenshot`. The front app must not change.
2. If needed, the same `StudioBackgroundPointer` in `win/Main.cpp` (WebView2 has no first-mouse issue but the
   focus rule is the same).

## Stage 2 (branch only, main frozen until v4.1.0) — Mac findings on 0b01ff9f

Mac session: `editor_ui` works (panel, view, model chest, choose Licence, error on an unknown panel). Background
computer-use clicks on dock tabs still did not switch the tab; `view_screenshot` without arguments answered
"Whole-window capture uses the current Studio window size and layout"; `app_screenshot` returned a stale frame.

Changes:
- `mac/Main.mm`: background presses are seen by an `NSEvent` local monitor (left down/up, every view, the
  WKWebView found by hit test) instead of `-[StudioFileDropWebView mouseDown:]`, which raw input on the web area
  can bypass. A press counts as foreground only when the window is key AND Studio is the active app (an inactive
  app can keep a key window).
- `mac/Main.mm`, no-focus runs only: WebKit window occlusion detection off for every Studio WebView and an
  `NSProcessInfo` user-initiated activity (no App Nap), so a covered Studio keeps painting.
- `NestedDockWorkspace.tsx`: when the page has no focus, a plain click on an inactive dock tab selects it (the host
  refuses panel input there unless the background gesture is recognised); an InputFlow select for the same press
  within 1.5 s is ignored, so nothing toggles twice.
- `StudioSession.cpp`: the whole-window `view_screenshot` error names the options to remove and points to
  `window: "scene"` for width/height/camera.

Run in the cloud: `npx tsc --noEmit`, `test:dock`, `test:shell` pass; `StudioSession.cpp` passes
`g++ -fsyntax-only -Wall -Wextra` (no new warnings). Main.mm not compiled (Mac only).

## Stage 3 — Studio took focus again; background clicks still dead (Mac, b2ce41cd)

Mac report: with `--no-focus` and Claude in front, app_click on dock tabs only hovered, Graph → Workbench (a plain
button) did nothing, a splitter drag only highlighted, a Workbench drag acted as a single click (pointermove with the
button held never arrived); `view_screenshot {}` worked. The user saw Studio take focus during these checks.

Reading: a click on a window of an inactive app activates it (AppKit click-to-activate, independent of
acceptsFirstMouse), so following the new "background click" rule made Studio steal focus; the first panel-input
samples of that press then arrived before the window became key and were refused. Synthetic clicks also seem to
carry click count 0 (WebKit fires no DOM `click`, so buttons fail while pointerdown/up work) and a held drag arrives
as mouse moves (hover only).

Changes (`mac/Main.mm`, `mac/StudioWindowPresence.h`):
- Without focus, the main and floating Studio windows are non-activating panels (`studioNewWindow`,
  `NSWindowStyleMaskNonactivatingPanel`, not floating, not hidden on deactivate): clicks reach the page and may make
  the window key for typing, but never activate Studio.
- The local event monitor restores click count 1 on presses/releases that carry 0, and turns mouse moves while its
  press is held into left-button drags.
- Without focus and while another app is active, the modal "discard changes" / "choose action" alerts answer Cancel
  and log `[focus] ...` instead of activating Studio.
- Without focus, every activation logs `[focus] Studio became active without --focus; last mouse press N s ago`
  to stderr, so a new report can tell a click from a programmatic activation.

Not compiled here (Mac only). Next on the Mac: same checks as before plus watch stderr for `[focus]` lines.

## Stage 4 — synthetic input timestamps (Mac, 32903588)

Mac: Studio no longer took focus at launch and the front app stayed Claude, but each computer-use action logged two
`[focus] ... last mouse press ~36000 s ago` lines (≈ machine uptime), once 5.58 s. Graph → Workbench worked on the
second try (click count fix); dock tab, splitter and Workbench drag still failed.

Reading: computer-use activates Studio for an instant to deliver input, and its synthetic events carry timestamp 0.
The monitor stored that 0 as the press time, so `StudioBackgroundPointer::owns` saw a 10-hour-old gesture and
refused it; the brief activation also made some presses look like foreground ones.

Changes (`mac/Main.mm`): press/release times come from `NSProcessInfo.systemUptime`, never the event; events with
timestamp ≤ 0 (left down/up/dragged/moved) are rebuilt with the current time; presses are recorded both by the app
monitor and by the WebView's mouseDown/mouseUp; without focus every press is treated as a background press; the
`[focus]` log says "no mouse press seen yet" when none was recorded and prints the raw event time.

## Stage 5 — Workbench drag (Mac, 1a00a24a)

Mac: front app never changed; dock tabs, Graph → Workbench and the splitter work. The Workbench preview drag still
acted as a click. Cause: `PanelInput.attach` (preview surfaces) took `buttons` from each pointermove, and WebKit
reports the hardware button state, which is 0 for synthetic input; the host saw a release and resolved Select.
`captureWidget` (splitters, tabs) already kept the mask from the press, which is why those worked.
Fix: `apps/studio-web/src/ui/panelInput.ts` keeps the pressed mask for the captured pointer until its release.
Test: `tests/markupPanelInput.test.mjs` "a held press keeps its button..." (fails before, passes after); test:scene 58/58.

## Stage 6 — second Studio from aiversemcp took focus (Mac, 4c7db7c4)

Mac: Studio was started from the bundle with `--no-focus` (no `--listen`), so it did not listen on 47321;
`aiversemcp` (CLAUDECODE=1) did not find it, started a second `AiverseStudioHTML5 --listen 47321` (ppid 1), and
that one came to the front.

Changes:
- `tools/mcp/main.cpp`: the Studio it starts also gets `--no-focus` as an argument (unless `--focus` or
  `AIVERSE_NO_FOCUS=0`), not only through the environment.
- `apps/studio-native/{mac,linux,win}/Main.*`: a no-focus Studio without `--listen` listens on the default agent port
  47321 when it is free (token-authenticated localhost link, as with `--listen`), so aiversemcp attaches to it; a busy
  port is logged as `[agent-link] port 47321 is busy ...`.
- `docs/agents/contracts/build-testing.md`: how to start Studio so MCP reaches it.

Checks here: `tools/mcp/main.cpp` passes `g++ -fsyntax-only -Wall -Wextra`. Shells not compiled (Mac/Windows only;
Linux needs WebKitGTK headers absent in the container).
