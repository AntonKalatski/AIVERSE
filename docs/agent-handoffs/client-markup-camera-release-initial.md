# The game client builds in Release again: MARKUP camera hooks are Debug-only

PR pending.

## Problem

Since a3d955776f (#424) every Release build of the game client stops in `apps/client/GameClientInput.cpp`: `out-of-line definition of 'markupCameraAvailable' does not match any declaration in 'aiverse::client::GameClient'` (also `markupCameraSnapshot`, `markupCameraNavigate`). `GameClient.h` declares the three methods inside `#if !defined(NDEBUG)`, and their only callers in `apps/client/main.cpp` are inside the same guard, but the definitions were not.

## Change

`apps/client/GameClientInput.cpp`: the three definitions are wrapped in `#if !defined(NDEBUG)` / `#endif`. Their bodies do not change, so Debug builds are the same.

## Verification

- `aiversebuild --target web` (Release, Emscripten 6.0.13) of the skirmish sample: fails on a3d955776f with the error above; builds with the change, and the client runs the map on Android Chrome.
- Not run: Release builds for Windows, Linux, Android, macOS, iOS (same file, same guard).

## Next

Nothing.
