# studio-panel-input — Stage 1: InputFlow for 2D Studio Web panels

Owner: inputflow. Branch `feature/hospital-engine-dec05` from `main` ec1ebe518. Requested by the Hospital SDK
(build-mode plan editor and campus site view), generic for every Studio Web or package panel.

## Problem

Studio Web panels that draw 2D documents (plans, schematics, maps) had no InputFlow entry point: only the
Scene viewport (`studio.viewportInput`) and native previews (`studio.previewSession.input`) resolve actions
natively. Package panels therefore attached raw DOM pointer handlers, which AGENTS.md forbids.

## API

- `apps/studio-native/StudioPanelInput.h` — `aiverse::studio::StudioPanelInput`, one canonical InputFlow per
  panel viewport, context `PanelControls`. Actions: Primary, Secondary, SecondaryRelease, Middle, Shift,
  PointerMotion, Pan (Middle chord), Zoom (wheel), Rotate/Delete/Cancel (pressed triggers). Resolves events
  `select`, `dragStart`, `drag`, `dragEnd`, `dragCancel`, `pan`, `zoom`, `hover`, `rotate`, `delete`, `cancel`
  with a 4 px drag threshold. `cancel()` uses `InputFlowAdapter::focusLost`. Rebindable keyboard mapping IDs
  101–104 (defaults R, Delete, Backspace, Escape); `applyKeyboardProfile` is transactional against defaults
  and rejects duplicates and non-rebindable keys.
- `apps/studio-native/StudioPanelInputHost.h` — `StudioPanelInputOwners`: JSON sample validation, DOM `code`
  mapping, owners keyed by (WebView, panel, viewport), LRU cap 64, unfocused sender cancels, profile fan-out.
- `apps/studio-native/StudioHost.cpp/.h` — `studio.panelInput` handled in `handleMessage` (needs sender and
  focus; game focus counts as unfocused), `studio.panelInput.get/set` beside `studio.previewInput.*`, profile
  file `studio-panel-input.json` in the user data directory, loaded once on first use.
- `apps/studio-web/src/ui/panelInput.ts` — `createPanelInput(invoke, {panel, viewport, onEvents})` exported from
  the Studio UI library. Captures pointer (with pointer capture), wheel (non-passive), keys on the element,
  blur and capture loss; one request in flight, batches of at most 64, overflow becomes a cancel. Text inputs
  inside the panel keep their keys. No action decisions in the browser.
- `apps/studio-web/src/types.ts` — typed methods and DTOs.

## Checks

- `c++ -std=c++20 -fsyntax-only -Wall -Wextra` on `apps/studio-native/tests/StudioPanelInputTests.cpp`: clean
  (Linux container, syntax only).
- `tsc --noEmit --strict` on `apps/studio-web/src/ui/panelInput.ts`: clean.
- CTest `studio_panel_input`, full Studio native build, Studio Web typecheck/build, real WKWebView use: NOT RUN
  (queued as a Mac job).

## Limits and next

- Touch pinch and gamepad are not mapped for 2D panels yet (single primary touch acts as Primary).
- No Studio settings UI for the four panel keys yet; `studio.panelInput.set` is available.
- Next: Mac job (build `aiverse_studio_panel_input_tests`, `aiverse_studio`, web typecheck), then the Hospital
  SDK migrates its build-mode SVG editor and adds drag placement on the site through this API.
