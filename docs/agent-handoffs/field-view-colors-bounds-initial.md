# Field view colors are not read before the color table

Base: main at 466bbd7bf0. Branch `fix/field-view-colors`, commits:
- c6c0ea6547 (`tests/tests_view.cpp`): test `field_view_unusable_colors_keep_preset`.
- cd29e26d25 (`engine/view/game/GameFieldView.cpp`): fix.

## Problem

`GameFieldView::parseLook` (`engine/view/game/GameFieldView.cpp:196`): when a field's `view.colors` is a non-empty list with no usable entry (for example `[5]`), no stop is filled and the padding loop copies `L.color[-1]`, an out-of-bounds read. In practice it copies `stops` into color 0, and all colors become garbage instead of the preset. The input is game JSON.

Found by clang-analyzer `security.ArrayBound`.

## Change

The padding runs only when at least one stop was filled; otherwise the preset stops and colors stay.

## Tests

New test `field_view_unusable_colors_keep_preset` (`tests/tests_view.cpp`): the same preset with and without unusable colors must give the same look.
- Red, test commit only: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47943528864 (failure: exactly the two new CHECKs, `tests_view.cpp:3388` stops and `:3389` color; no other FAIL).
- Green, with the fix: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47943572128 (success).
- Full Linux x64 gcc run on 3be48e51ab, all CTest: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48185410793 — success, 697 of 697 tests pass.

## Not run

Windows MSVC, macOS, web.

## Next step

Review, then PR to upstream.
