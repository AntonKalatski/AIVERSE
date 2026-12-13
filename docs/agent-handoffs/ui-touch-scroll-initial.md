# ui-touch-scroll — stage 1 handoff (2026-12-13)

Owner: inputflow (game UI input). Branch: `claude/project-thread-sdybl6`. Status: implemented.

## Problem

User report: on phones UI content scrolls very badly, and the main menu often does not scroll at all.
Cause: `UiLayer` turned a touch into a RmlUi mouse press/move/release, and RmlUi 6.1 has no touch scrolling
(only wheel, middle-button autoscroll and dragging the scrollbar). `#menu`, `#lobby` and `#modal` in
`engine/assets/ui/theme.rcss` had no `max-height` / `overflow`, so on a landscape phone they ran past the screen.

## Architecture / API

- `engine/ui/UiTouchScroll.h` — `aiverse::ui::TouchScroll`: slop 8 dp (tap vs pan), 1:1 pan, release velocity over
  the last 100 ms, fling with exponential friction 2.6/s integrated exactly (frame-rate independent), stop at edge,
  touch during a fast fling catches it (not a tap), rested finger (80 ms) does not fling. `GPU-TWIN: exempt`
  (UI control logic, recorded in docs/agents/inputflow.md).
- `engine/ui/UiLayer.cpp` — private InputFlow (context `UI.TouchScroll`, actions `UiScrollContact`, `UiScrollPan`,
  mapping IDs 1-3) fed by `platform::InputFlowAdapter` with the primary UI touch only. At slop crossing the nearest
  ancestor scrolling along the main axis (or the other axis) becomes the target; the RmlUi press is cancelled
  (`ProcessMouseLeave` + `ProcessMouseButtonUp`, hover null so no click). Unrounded offsets are kept because
  `Element::SetScrollTop` rounds. Fling advances in `update()`. Scrollbars, sliders, text fields, select and
  `drag` elements keep the finger. New public `UiLayer::touchScrolling()`.
- `engine/assets/ui/theme.rcss` — `#menu`, `#lobby`, `#modal`: `max-height`, `overflow-y: auto`,
  `box-sizing: border-box` (widths raised by the padding so the boxes keep their size).
- `engine/ui/UiTextFit.cpp` — the localization fit check no longer reports text as cut by the screen along an
  axis where an ancestor scrolls.

## Changed paths

CMakeLists.txt, engine/ui/UiTouchScroll.h, engine/ui/UiLayer.cpp, engine/ui/UiLayer.h, engine/ui/UiTextFit.cpp,
engine/assets/ui/theme.rcss, tests/ui_touch_scroll.cpp, tests/ui_viewport.cpp, docs/enhanced-input.md,
docs/ui-scripting.md, docs/agents/inputflow.md, skills/ui/aiverse-input/SKILL.md, docs/devlog/systems.json,
docs/devlog/entries/2026-12-13-ui-touch-scroll.json, docs/devlog/media/2026-12-13-ui-touch-scroll/*,
docs/agents/feature-policy.json, docs/features/ui-touch-scroll.json.

## Tests (cloud Linux, GCC, Debug)

- `aiverse_ui_viewport_tests` PASS (touch scroll: 0 failures; embedded UI and screen reader 0 failures). Mutation
  check: disabling `SetScrollTop` in `moveTouchScroll` makes 5 touch scroll checks fail. 5 repeated runs stable.
- Real client: `AiverseGame --project demos/client-command-controls --size 800x360` with `AIVERSE_TOUCH_EMULATE=1`
  under Xvfb (GLES llvmpipe), driven by xdotool: menu scrolls to the bottom by a finger drag over "Online game"
  (lobby did not open), a flick returns it to the top, a tap selects "Hard". Frames in the devlog entry.
- NOT RUN: Mac quick gate, Android A05s, iPhone, web.

## Risks / limits

- Integration tests use real time (sleeps of 2-8 ms); a stalled CI machine (>80 ms between moves) could miss a fling.
- No rubber-band overscroll; no nested scroll hand-off when the inner box reaches its edge mid-gesture.
- A game skin that set its own `#menu` width now gets border-box sizing (no skin in the repo or AIVERSE-PACKAGES does).

## Next

Device check on Galaxy A05s (Android GLES) and iPhone: open the main menu in landscape, swipe the menu and the lobby,
flick a long list (how-to), tap buttons after a fling. If wanted: rubber-band overscroll via a translate on the content.
