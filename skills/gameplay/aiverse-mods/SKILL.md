---
name: aiverse-mods
description: Let players mod an AIVERSE game - turn mods on in game.json, decide what signed (trusted) and unsigned (sandboxed) mods may change, author, sign and test mods (assets, data patches, UI, logic through Lua twins of native modules), read load order and conflicts.
---

# Player mods

References: `docs/mods.md` (guide), `engine/mods/Mods.h` (format, trust, order, overlay), `engine/game/NativeLua.h` (Lua twins), `docs/protected-build.md`, Studio plugin trust (`docs/handoff/studio-html5/plugin-extensions.md`, P6).

1. The game decides. `mods_policy_set {enabled: true, allow: [...], sandbox: [...], allowUnsigned, authors: [{name, keys}]}` writes `game.json` `mods` (undoable). Permissions: `assets` (non-JSON files), `data` (JSON files and merge patches: rules, types, maps), `ui` (files under `ui/`, UI Lua), `logic` (Lua twins of the game's native modules). Trusted = `mod.sig` by a key in `authors` (or the `trust` file, verified-authors.json format); everyone else is sandboxed (default `assets` + `data`; `allowUnsigned: false` runs only trusted mods). Off by default.
2. Never moddable: `game.json`, `native/`, `mods/`, packs, gameplay Lua outside `ui/`. Mods never ship native code (shipped games load no code on any platform). Logic is a Lua twin: `logic/<module>.twin.lua` replaces the hooks of the game's native module `<module>` (same contract as LivePatch twins); it needs a build with simulation Lua (any game with `nativeModules` has it).
3. Protected build (`protection.encryptAssets`): mods may add files, but every file of the game's encrypted pack stays the game's own (no replacements, no data patches of it, so no logic either). Say this to the user when both are on.
4. Author a test mod in the project's `mods/` folder (never packed): `mods_new {id}`, put files under `files/<content path>`, JSON merge patches (RFC 7386) under `patches/<content path>.json`, twins under `logic/`, then `mods_manifest_update {mod: "mods/<id>"}`. Check with `mods_resolve` (order, trust, granted permissions, conflicts, setHash) and `mods_preview_file {path: "rules.json"}` (the file as the game reads it). Studio: Player mods panel (gameplay group).
5. Sign and ship outside Studio: `python3 tools/mods/aiverse_mod.py keygen KEY` (same keys as Studio plugin signing; never commit a key), `manifest DIR`, `sign DIR --key KEY`, `verify DIR --trust FILE`, `pack DIR OUT.zip`. Any change after signing needs a new signature.
6. Players install a mod by unpacking it into `<user data>/mods/<id>/`; the order and disabled list live in `mods/order.json` (UI Lua: `mods.list()`, `mods.setOrder(json)`; applies at the next start). Later mods win; conflicts (file, JSON key, logic) are logged and reported. Multiplayer peers and replays must have the same `setHash`.

Runtime: `AIVERSE::mods` (engine/mods), client `apps/client/ClientMods.cpp`, overlay `platform::setContentOverlay`. Tests: CTest `mods`, `python3 tools/mods/test_aiverse_mod.py`, `python3 tests/mods_mcp.py`.
