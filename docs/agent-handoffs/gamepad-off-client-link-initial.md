# The client links again with the gamepad module off

PR #320. Code commit 715ef63f7.

## Problem
A project whose `packaging.engineModules` in `game.json` does not list `gamepad` builds the client with `-DAIVERSE_CLIENT_WITH_GAMEPAD=OFF`. That client does not link. MSVC:

```
LNK2019: unresolved external symbol ClientGamepad::keyFromName(std::string const&)
LNK2019: unresolved external symbol ClientGamepad::keyName(platform::Key) referenced in GameClient::event
LNK1120: 2 unresolved externals
```

`ClientGamepad::keyName` and `keyFromName` are defined in `apps/client/ClientGamepad.cpp`. With the module off CMake compiles `apps/client/ClientGamepadDisabled.cpp` instead. But the two functions name keyboard keys and are used for keyboard hotkeys with or without a gamepad: `ClientScriptCmd.cpp`, `ClientUi.cpp` and `GameClient.cpp`.

## Fix
The two definitions move unchanged from `ClientGamepad.cpp` to the new `apps/client/ClientGamepadKeys.cpp`. CMake adds it to every client target and to `aiverse_hosted_client` next to `ClientServices.cpp`, outside the gamepad choice, and to `aiverse_tests`, which also compiles `ClientGamepad.cpp`. The declarations in `ClientGamepad.h` stay as they are.

No other build list names `ClientGamepad.cpp`.

## Tests
Project: only `game.json` with `"packaging": { "engineModules": [] }`.

- Windows MSVC packaged client with `engineModules: []`: before (main 7c51de579) — 2 unresolved externals; after — the client links, runs 30 frames (`AIVERSE_EXIT_AFTER_FRAMES=30`) and exits with code 0.
- ⚪ Not run: a build with the gamepad module on, `aiverse_tests`, Linux, macOS, Android, iOS and web.
- ⚪ No test added: no existing test or CI job builds the client with a module off, and the only check is a full packaged client build.
