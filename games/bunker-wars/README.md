# Bunker Wars port

## Computer player (`native/bw-ai`)

The Bunker Wars / AI6 computer player ported as code (Bishop / Ashley algorithms, per-skill casters, debuts, map bot
triggers, difficulty profiles). Rules `"ai": {"controller": "bw", "bw": {...}}`; map players' `"bot"` picks a profile.

Use it from a Bunker Wars project's `native/CMakeLists.txt`:

```cmake
add_subdirectory("${AIVERSE_NATIVE_ENGINE_ROOT}/games/bunker-wars/native/bw-ai" bw-ai)
```

Linking the module registers the controller kind `bw` (`AIControllerRegistrar`, `engine/game/AIControllers.h`); a
build without it rejects `ai.controller: "bw"` with "unknown controller". The engine-side hooks it uses are generic
(exact send counts, hypnotised sends, per point counters, bot trigger actions).

Tests: `aiverse_bunker_wars_tests` (CTest `bunker_wars_ai`, `games/bunker-wars/tests`). They need the `shroomwars`
template package in `AIVERSE_TEMPLATES_DIR`.
