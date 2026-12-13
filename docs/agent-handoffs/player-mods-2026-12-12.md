# Player mods — stage 1 handoff (2026-12-12)

Feature: `docs/features/player-mods.json`, roadmap `gameplay/player-mods` (target 4.1.0), guide `docs/mods.md`,
skill `skills/gameplay/aiverse-mods`.

## Commits (branch claude/project-thread-5are4q)

- b394760d — engine/mods (format aiverse-game-mod-1, Ed25519 verify = SHA-512 + Monocypher curve check, policy,
  trust, order through `lib::topological`, conflicts, setHash, RFC 7386 patches), `platform::setContentOverlay`
  (std + Android readers; protected builds never pass their own encrypted files to the overlay), client activation
  (`apps/client/ClientMods.cpp`, UI Lua `mods.*`), `nativeModules[].modTwin` applied in `NativeModules::load`,
  `mods_*` Workspace ops, Studio Player mods tool panel, `tools/mods/aiverse_mod.py`, aiversebuild never packs `mods/`.
- 7be5e19a — C linkage for Lua in ClientMods (AiverseGame link), `tests/mods/mods_logic.cpp`.

## Evidence (tested SHA ed8f7f51: branch with origin/main merged at b8b700aa; Linux x64 clang Release)

| Report | What |
|---|---|
| player-mods-unit | CTest `mods`: 75 checks (RFC 8032 vectors, Python-tool signature, manifest rules, trust, order, conflicts, overlay) |
| player-mods-logic | CTest `mods_logic`: mod twin via overlay = C++ v2 for 300 ticks; broken twin skipped, C++ runs |
| player-mods-tool | `tools/mods/test_aiverse_mod.py` 4 tests incl. the engine accepting a tool-signed mod and refusing it after tampering |
| player-mods-mcp | CTest `mods_mcp`: policy set/refuse/read-back, scaffold, manifest, sandboxed vs signed-trusted, key conflict, preview, confinement |
| player-mods-studio-web | `tsc`, `test:dock` 80, `test:shell` 68 |
| player-mods-guards | check_layers OK, genre guard unchanged (ident 0, game 0, word 5), skill catalog check |

Manual: AiverseGame (Vulkan lavapipe, Xvfb) on the mushrooms template with `mods.enabled` and an unsigned data mod
in `AIVERSE_MODS_DIR`: log `[mods] giant-villages 1.0.0: sandboxed`, villages bigger with orange light
(docs/devlog/media/2026-12-12-player-mods/01.jpg). Without the folder the frame is the original.

## Not run / limits

- Mac quick gate, Windows, Android, iOS, web builds (Android reader changed: compile not run here).
- Protected build with mods: logic in `detail::overlayRead` reviewed, not run (needs a protected build).
- Native Studio window capture of the Player mods panel (generic ToolPanel over `mods_*`).
- `aiverse_tests` did not compile on this main (`tests/geometry/runtime.inc` includes the missing
  `tools/modeling/Modeling.h`, unrelated to this feature).
- Not covered: streamed-world worker reader (`platform::makeContentReader`) reads without mods; hosted client in
  Studio does not activate mods; no in-game mod browser (UI Lua gets `mods.list/setOrder`).

## Next

Stage 2 candidates: mods in the streamed-world reader, a ready mod browser screen in engine UI, Studio "Test with
mods" play button, catalog distribution of signed mods (AIVERSE-PACKAGES), multiplayer lobby showing setHash.
