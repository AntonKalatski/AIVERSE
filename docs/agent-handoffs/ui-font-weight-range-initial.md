# UI no longer crashes on an out-of-range font-weight in RCSS

Base: main at 466bbd7bf0. Branch `fix/ui-font-weight-range`, commits:
- b43af849d2 (`tests/ui_font_effects.cpp`): test check for an out-of-range weight.
- 73e0d7f975 (`engine/ui/UiFont.cpp`): fix.

## Problem

`UiFontEngine::GetFontFaceHandle` (`engine/ui/UiFont.cpp:163`) scores each face as family 4000 + style 2000 + 1000 - |weight - wanted| and starts with `bestScore = -1`. RmlUi parses `font-weight` as a plain number and casts it to uint16 without a 1..1000 check, so `font-weight: 9000` (or `-1`, read as 65535) makes every score negative, `best` stays null and `best->weight` crashes. Games ship RCSS, so the input is game content.

Found by cppcheck `nullPointer`; RmlUi was read to confirm it does not clamp the value.

## Change

A face is taken when none is picked yet: `if (!best || score > bestScore)`.

## Tests

New check in `tests/ui_font_effects.cpp`: weight 9000 must still get a face.
- Red, test commit only: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47945202319 (failure: `aiverse_ui_viewport_tests` SEGFAULT).
- Green, with the fix: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47945254929 (success).

## Not run

Windows MSVC, macOS, web.

## Next step

Review, then PR to upstream.
