# A staged terrain shader rejected with a compile log is not rebuilt every frame

Base: main at 27dae8195f. Code commit e140e84d3a.

## Problem

`TerrainRenderer::prepareFrame` builds the terrain shader of the wanted tier in the staged path (`engine/view/game/GameTerrainRender.cpp`, label "terrain staged pipeline"). These shaders set `requireLinkedProgram`, so `createShader` builds them at once and returns an invalid handle on failure.

68f3b8a4dd prints every staged failure (`[terrain] staged tier <n> shader: <log>`). But only a `link: ` error marks the slot failed. A compile rejection (`vertex shader: ` / `fragment shader: ` with a driver log) is built again in every frame: each time a blocking compile of the same source, and now each time one more line in the log.

## Change

In the staged loop, on GLES3 (WebGL, Android):

- `link: ` errors (as before), and `vertex shader: ` / `fragment shader: ` errors that carry a driver log, mark the slot failed. The print of 68f3b8a4dd stays as it is; with the mark it appears once.
- A compile error with an empty log stays retryable. A lost context gives that (the status query fails, the log is empty), like an allocation failure.

Why a mark is safe here: on GLES3 `TERRAIN_GL_NORMAL_ATLAS` is always 0, and detail, dynamic GI and compact GI are in the slot index (`dbase`). One slot always has one source, so a mark cannot block a different source. The mark is cleared when a pipeline for the slot is committed and on shutdown, as before.

Not covered: desktop GL 3.3 and Metal keep their retry rule.

## Tests

New test `terrain_staged_compile_rejection_with_log_is_not_rebuilt_each_frame` (`tests/tests_script_commands.cpp`): a fake GLES3 device rejects staged tiers 2 and 1 and accepts tier 0. Two frames are prepared and committed.

- With a log (`fragment shader: ERROR: ...`): the rejected tiers are not built again in the second frame.
- With an empty log (`fragment shader: `): they are built again.

Windows MSVC 2022, Release, `aiverse_tests` at e140e84d3a:

- The whole suite passes: 851 tests, 275841 checks, 0 failed.
- The new test fails with the code of main (`dev.rejected==afterFirst` in the with-log case; checked on the first base 61bf38b45, whose rule is the same), and passes with this change.

## Not run

- Linux, web, Android, macOS.
- A real device that rejects a terrain shader at compile time: none known now.

## Next step

Mac quick gate on the merged tree.
