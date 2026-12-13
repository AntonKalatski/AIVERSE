# Project history labels are cut at whole UTF-8 characters

Base: main at 73f4859e16. Branch `fix/project-history-utf8-label`, code commit b4c65f69fa.

## Problem

`ProjectHistory::record()` and `recordMove()` in `apps/editor/core/ProjectHistory.h` keep `label.substr(0,256)`. Labels include asset paths (`Delete asset: <path>`, `Create folder: <path>`), so a long path with Cyrillic or other multi-byte names can be cut inside a character. The broken byte then shows in the undo list and is written to the saved history.

## Change

New static `ProjectHistory::labelPrefix()`: at most 256 bytes, moved back to a UTF-8 character start. Both call sites use it. The 256-byte limit of the history file reader is unchanged.

## Verification

- `apps/studio-native/tests/StudioOwnerHistoryTests.cpp` built with MSVC 2022 (with `engine/data/Json.cpp`, `engine/pack/Sha256.cpp`, `engine/core/Fixed.cpp`): all 10 PASS lines, new one `PASS labels cut at whole UTF-8 characters`.
- The same test against the old header fails at the new check.
- Fork verify run, Linux gcc, target `aiverse_tests`: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48970192014 — `ProjectHistoryPersistence.cpp` and `Workspace.cpp` (both include the header) compiled into `aiverse_editor_core` with `-Werror`; `aiverse_tests` Passed (1/1, 105 s).

## Not run

macOS; the CMake target `aiverse_studio_owner_history_tests` on Linux (fork Linux CI has no webkit2gtk, so Studio targets are off); Mac quick gate.

## Next step

Review, then squash into main.
