# The web client without the user-scripts module builds again with -Werror

Base: main at 0d6a8c0cd3. Branch `fix/gamecore-no-user-scripts-unneeded`, code commit 9e6958ecda (`engine/game/ScriptEngine.cpp`).

## Problem

With `AIVERSE_GAME_WITH_USER_SCRIPTS=OFF` (`AIVERSE_GAME_NO_USER_SCRIPTS=1`), `ScriptEngine::load` registers the Lua handler functions only inside `if constexpr (kUserScriptDispatch)`. The discarded branch still names them, so clang keeps them as referenced but never emits them, and with `-Werror` it stops:

```
engine/game/ScriptEngine.cpp:479:5: error: function 'lOn' is not needed and will not be emitted [-Werror,-Wunneeded-internal-declaration]
```

The same error follows for `lEvery`, `lOnArea`, `lAfter` and `lOnFieldThreshold`. The `web` job of the "GameCore packaged optional modules" workflow fails at the step "Link with user script dispatch also disabled (stock Lua retained)", so the later steps of that job (computer player disabled) never run.

## Change

`engine/game/ScriptEngine.cpp`: the five functions are marked `[[maybe_unused]]`, with a one-line comment. No behaviour change; with user scripts enabled they are registered as before. `addHandler` and the other helpers stay referenced through these functions, so no further warning appears.

## Tests

- Local syntax check with Emscripten 6.0.13 (the CI version), flags of the failing step (`-O3 -Wall -Wextra -Wpedantic -Werror`, `AIVERSE_GAME_NO_USER_SCRIPTS=1`, `AIVERSE_GAME_NO_ACTOR_SYSTEMS=1`, `AIVERSE_GAME_NO_VOXEL_SYSTEMS=1`): main at 0d6a8c0cd3 gives the five errors; the branch compiles clean.
- Fork run of the workflow (`workflow_dispatch`): RESULT_PENDING

## Not run

Native builds (the change is an attribute only), macOS.

## Next step

Review, then integration into main.
