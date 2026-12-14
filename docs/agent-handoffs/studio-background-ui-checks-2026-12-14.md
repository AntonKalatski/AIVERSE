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
