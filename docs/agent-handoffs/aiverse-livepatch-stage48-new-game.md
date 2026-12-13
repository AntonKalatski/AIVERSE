# LivePatch Stage 48 — several edits on one pause, new game from an empty project (handoff)

Branch `claude/project-thread-c97vtr`. Item 6 of the MARKUP 4.1.0 order (docs/markup.md "4.1.0 scope").

## What changed
- `apps/client/MarkupDebugHost.h`: "Next edit (stay paused)" (`nextEditAllowed`, `nextEdit`, `nextEditRequested_`, `editsThisPause_`): closes the resolved LivePatch session, recaptures the paused frame, clears marks and comment; frame-local reset shared with the camera capture (`forgetFrameState`); the frame returns early while a new frame is captured. Driver: `AIVERSE_MARKUP_E2E_PATCHES`, `AIVERSE_MARKUP_E2E_COMMENT_<n>`, step 13.
- `apps/client/GameClientLivePatch.cpp`: `look:<type>` loads a not-yet-loaded type on the pause.
- `tools/agent_bridge/e2e_agent.py`: `--after <unix time>`.
- Docs: docs/livepatch.md Stage 48, docs/markup.md.

## Evidence (real runs, Linux Debug)
- E2E: empty project (as `Projects.cpp` writes it) paused at tick 27; four agent edits accepted on that one pause (Logic `types`, Logic `rules`, Material `look:hq`, Ui `ui:hud.rml`); tick stayed 27; after Resume the game ran with the new types, the town hall and the HUD goal. Frame: project files `markup-livepatch/18-new-game-one-pause.png`.
- First attempt found two bugs, both fixed and rerun: ImGui assert when the recapture happened mid-frame (now deferred / early return); `look:worker` refused "no loaded type" after the types reopen (now loads on demand).
- `pytest tests/agent_bridge`: 46 passed, 16 subtests. `-DNDEBUG` syntax check of `GameClientLivePatch.cpp`: no errors.
- Not run: Mac, phones, web.

## Next
4.1.0 MARKUP list done on Linux. Open: Mac/Metal and phone runs; LivePatch edits in a network match (lockstep-wide patch); devlog entries and roadmap flips for #471–#478 and this stage.
