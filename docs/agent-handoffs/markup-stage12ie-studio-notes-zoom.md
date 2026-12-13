# MARKUP Stage 12I-E handoff: Studio mark notes and frozen-frame zoom

Branch: `claude/markup-studio-notes` (based on main `cfc5388b`).

## Changed
- `apps/studio-native/StudioMarkupDraft.h`: optional per-stroke `note` string applied through `Session::setNote`; a note can stand in for a blank comment.
- `apps/studio-web/src/panels/GameMarkup.tsx`, `GameMarkup.css`, `markupNotes.ts`, `types.ts`: numbered badges on marks, one note field per mark, review enabled by comment or any note; blank notes are not sent.
- `apps/client/MarkupView.h` (new), `MarkupDrawingInput.h`, `MarkupDebugHost.h`: zoom/pan of the frozen image through InputFlow actions in `Markup.Drawing` (wheel, middle/right drag, pinch, two-finger drag). Drawing clipped to the frame box; a second finger cancels a stroke; zoom chip resets to fit. Presentation only.
- Tests: `tests/markup/markup_view.cpp` (new, CTest `markup_view`), `tests/markup/markup_drawing_input.cpp` (view, clip and second-finger cases; the earlier "second finger is ignored" expectation now cancels the stroke), `apps/studio-native/tests/StudioGameSurfaceTests.cpp` (note draft cases), `apps/studio-web/tests/markupNotes.test.mjs` (in `test:scene`).

## Evidence (Linux x86_64, GCC 13, this session)
- Portable markup tests with `-Wall -Wextra -Werror -fsanitize=address,undefined`: 24/25 PASS; `markup_drawing_input` 101 checks, `markup_view` 11 checks. `markup_studio_capture` fails to build only under ASan+`-Werror` (known GCC maybe-uninitialized false positive in `StudioMarkupCapture.h`, unchanged here).
- Studio draft checks from `StudioGameSurfaceTests.cpp` compiled standalone with the real `Json`/`Fixed` sources under ASan/UBSan: pass; the same checks abort on the previous header.
- `apps/studio-web`: `tsc --noEmit` clean, `npm run test:scene` 54/54, `test:history` pass.
- `AiverseGame` Debug built; run under Xvfb with `--gfx vulkan`: desktop 1280x760 wheel zoom to 266%, middle-drag pan, mark drawn while zoomed lands correctly after fit, camera identical after Close & resume; phone portrait 430x900 (`AIVERSE_TOUCH_EMULATE=1`) wheel zoom 405% with chip on the frame corner.

## Not run
Pinch on a real touch device (unit-tested only), Studio native/HTML in a running Studio, Windows-only `aiverse_studio_game_surface_tests` target, Mac quick gate and Metal.

## Next
Mac quick gate on the merged tree; real-device pinch check.
