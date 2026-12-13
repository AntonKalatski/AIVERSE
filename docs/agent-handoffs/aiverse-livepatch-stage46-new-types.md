# LivePatch Stage 46 — new types from scratch on pause (handoff)

Branch `claude/project-thread-c97vtr`. Item 4 of the MARKUP 4.1.0 order (docs/markup.md "4.1.0 scope").

## What changed
- `engine/livepatch/TypesPatch.h` (new): payload parser, `appendTypes`, `TypesPatchAdapter`.
- `engine/game/Save.cpp`: per-type player arrays padded when the rules have appended types.
- `apps/client/GameClient{.h,LivePatch.cpp}`: `prepareLivePatchTypes`, `reopenPausedWithRules` (display rules, view/effects init, `startMatch` with the in-memory save, immediate type loading), Logic adapter = `EitherAdapter(types, Stage 33 owners)`, context line.
- `apps/client/MarkupDebugHost.h`: task text; `AIVERSE_MARKUP_E2E_ROLLBACK=1` makes the acceptance driver roll back instead of accepting.
- `tests/livepatch/types_patch.cpp`, CMake `livepatch_types`.
- Docs: docs/livepatch.md Stage 46, docs/markup.md.

## Evidence (real runs)
- `ctest -L LIVEPATCH` (11 built tests incl. `livepatch_types`, `livepatch_relaunch`, `livepatch_logic`): 100% passed. `aiverse_tests`: 279661 checks, 0 failed. `GameClientLivePatch.cpp` `-DNDEBUG` syntax check: no errors.
- E2E Linux/Vulkan: accept run (new types visible, game continues after Resume) and rollback run (original frame back). Frame: project files `markup-livepatch/16-new-types-before-after.png`.
- Not run: Mac, phones, web.

## Next
Item 5: multiplayer MARKUP pause owned by the client that paused.
