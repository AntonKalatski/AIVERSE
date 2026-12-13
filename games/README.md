# Game code outside the engine

The engine has no genres and knows no concrete game. Code written for one game lives here, as that game's native
modules (docs/native-modules.md), never under `engine/` or `libraries/`:

| Game | What | Path |
|---|---|---|
| Bunker Wars port | computer player, rules `"ai": {"controller": "bw"}` | `bunker-wars/native/bw-ai` |
| Voxel sandbox | match systems (rules `"voxelGame"`), session, view, client and server apps | `voxel-sandbox/native`, `voxel-sandbox/apps` |

A game's project builds with its modules through its own `native/CMakeLists.txt` (or `-DAIVERSE_NATIVE_DIR` pointing
at `games/<game>/native`). A module registers what it adds (an AI controller kind, a native module) itself; the engine
core only sees the names in the project's data. Each game keeps its tests next to its code (`games/<game>/tests`),
built by the engine's CMake when tests are on.

A game's match systems (a whole-match `HostSystems`) register with the one game host through
`game::HostSystemsRegistrar` (`engine/game/HostSystems.h`). The voxel sandbox compiles its registration object into
every program that links `aiverse_game` (`voxel-sandbox/native/CMakeLists.txt`), so a voxel project runs in the
headless runner, the server, the client and Studio exactly as before; the engine core never names it.
