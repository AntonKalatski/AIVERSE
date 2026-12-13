# Player mods

A game made with AIVERSE can accept mods from its players: new and replaced models, textures and sounds, changed
rules and maps, UI, and gameplay logic. The game decides whether it accepts mods at all, what a mod may change, and
whose signatures it trusts. Trust works like Studio plugins: a mod signed by an author the game lists runs with every
permission the game allows (trusted); every other mod runs in a sandbox with the permissions the game opens to
unsigned mods. Nothing changes for a game that does not turn mods on.

## The game's policy — `game.json` "mods"

```json
"mods": {
  "enabled": true,
  "allow": ["assets", "data", "ui", "logic"],
  "sandbox": ["assets", "data"],
  "allowUnsigned": true,
  "authors": [{"name": "My Studio", "keys": ["<base64 Ed25519 public key>"]}],
  "trust": "mods-trust.json",
  "maxMods": 64,
  "maxMegabytes": 512
}
```

| Field | Default | Meaning |
|---|---|---|
| `enabled` | `false` | The shipped game reads mods. |
| `allow` | all four | What trusted mods may change. |
| `sandbox` | `["assets", "data"]` | What all other mods may change (always within `allow`). |
| `allowUnsigned` | `true` | `false`: only mods signed by a trusted author run. |
| `authors` | none | Trusted authors and their public keys. |
| `trust` | none | A content file with more authors, in the format of Studio's `verified-authors.json` (`{"schema":3,"authors":[{"name","keys"}]}`). |
| `maxMods`, `maxMegabytes` | 64, 512 | Limits on active mods and their total size (also 64 MiB per file). |

Permissions:

| Permission | Lets a mod change |
|---|---|
| `assets` | Non-JSON content files: models, textures, sounds, fonts, images. |
| `data` | JSON content: rules, types, maps and other data, by replacement or JSON merge patch. |
| `ui` | Files under `ui/`: UI documents and UI Lua. |
| `logic` | The gameplay hooks of the game's native modules, through Lua twins (below). |

Edit the policy in Studio (**Player mods** panel, gameplay group), through MCP `mods_policy_set`, or by hand.

## A mod

A mod is a folder named by its id. Players unpack it into the game's user data folder, `mods/<id>/`.

```
bigger-tanks/
  mod.json
  mod.sig                         optional: the author's signature
  files/models/tank.glb           replaces (or adds) the content file models/tank.glb
  patches/rules.json              JSON merge patch (RFC 7386) of rules.json
  logic/income.twin.lua           Lua twin of the native module "income"
  README.md                       top-level extras are listed but not loaded
```

```json
{
  "abi": "aiverse-game-mod-1",
  "id": "bigger-tanks", "version": "1.0.0", "title": "Bigger tanks", "author": "someone",
  "game": {"id": "my-game", "version": ">=1.0.0 <2.0.0"},
  "permissions": ["assets", "data"],
  "requires": {"tank-pack": ">=1.0.0"},
  "conflicts": ["tiny-tanks"],
  "loadAfter": ["hd-textures"], "loadBefore": [],
  "files": {"files/models/tank.glb": "<sha256>", "patches/rules.json": "<sha256>", "README.md": "<sha256>"}
}
```

- Every file is listed with its SHA-256 and each needs its permission; the game refuses a mod whose files differ.
- Never moddable: `game.json`, `native/`, `mods/`, `protected-keys/`, packs, and gameplay Lua outside `ui/`.
- Mods never contain native code. Shipped games load no code on any platform (iOS, Android and the web forbid it).
- A patch of a file the game does not have starts from an empty object; `null` in a patch removes a key.

### Logic: Lua twins

A native module of the game (`native/<module>/`, [native modules](native-modules.md)) can have a Lua twin: the same
gameplay hooks in the deterministic simulation Lua the engine already runs for LivePatch
([Lua twins](native-modules.md#lua-twins-livepatch-debug-builds), `engine/game/NativeLua.h`). A mod with the `logic`
permission ships `logic/<module>.twin.lua`; the game runs it instead of that module's C++ hooks. Configuration, live
fields and presentation stay C++. The twin is written into the composed rules (`nativeModules[].modTwin`), so it is
part of the game data that replays, saves and multiplayer peers compare. A twin that does not compile, or that the
module's state refuses, is skipped and the C++ hooks run (the reason goes to the log). A build without simulation Lua
(a game with no native modules and no scripts) ignores mod logic.

## Trust and signatures

The author signs `aiverse-mod-1\n<game id>\n<mod id>\n<version>\n<sha256 of mod.json>` with Ed25519. `mod.json` lists
the digest of every file, so the signature covers the whole mod. Keys are the same as Studio plugin signing: one author
key signs plugins and mods.

| Mod | Runs as |
|---|---|
| Valid signature by a key in `authors` / `trust` | Trusted: the permissions in `allow` |
| Unsigned, or signed by an unknown key | Sandboxed: the permissions in `sandbox` (not at all with `allowUnsigned: false`) |
| Signature that does not match | Refused |

A mod that asks for more than it would get is refused as a whole, with the reason ("needs logic, which this game
gives only to signed mods"), rather than loaded half-way.

```sh
python3 tools/mods/aiverse_mod.py keygen KEY_FILE      # once; prints the public key for game.json; never commit KEY_FILE
python3 tools/mods/aiverse_mod.py new DIR --id bigger-tanks --game my-game --game-range ">=1.0.0 <2.0.0"
python3 tools/mods/aiverse_mod.py manifest DIR         # lists files, digests and needed permissions
python3 tools/mods/aiverse_mod.py sign DIR --key KEY_FILE
python3 tools/mods/aiverse_mod.py verify DIR --trust mods-trust.json
python3 tools/mods/aiverse_mod.py pack DIR bigger-tanks.zip
```

## Load order and conflicts

1. The player's order (`mods/order.json`: `{"schema":1,"order":[ids],"disabled":[ids]}`), then mods by id.
2. `requires`, `loadAfter` and `loadBefore` move a mod only as far as needed; a cycle turns the mods in it off.
3. A missing, disabled or out-of-range requirement turns a mod off, and so does a declared conflict with a mod that
   loads earlier.

Later mods win. The game reports and logs every overlap: `file` (two mods replace one file), `key` (two patches set
the same JSON key, or a parent of it) and `logic` (two mods give one module a twin). The active set has an identity,
`setHash` (SHA-256 of ids, versions, manifest digests and granted permissions; empty without mods): multiplayer peers
and replays compare it like the content pack hash.

In the game's UI Lua: `mods.list()` returns the report as JSON text (`game.decode`), `mods.setOrder(json)` saves the
player's order and disabled list (applies at the next start). On desktop, `AIVERSE_MODS_DIR` adds a second mods folder
for authors.

## Protected builds

A protected build ([protected-build.md](protected-build.md)) may still accept mods, but a mod never replaces or patches
a file of the game's own encrypted pack: the client asks the mods only for files the pack does not hold. Mods can add
new files (a new map, a new model the game's data does not name yet); data patches of the game's rules and mod logic
have no effect there. Studio and `mods_policy_get` say so when both are on.

## For game authors

- Test mods in the project's `mods/` folder (never packed into the game): `mods_new`, `mods_manifest_update`,
  `mods_resolve` (order, trust, permissions, conflicts, setHash) and `mods_preview_file` (a file as the game reads it).
- Native API: `engine/mods/Mods.h` (`resolve`, `ModSet::read`, `policyFromGame`), `engine/mods/Ed25519.h`; the client
  installs it with `platform::setContentOverlay` (`apps/client/ClientMods.cpp`).
- Not covered yet: the streamed-world worker reader (`platform::makeContentReader`) reads the game's files without
  mods, and the in-game mod browser is the game's own UI (the `mods` Lua table gives it the data).

Tests: CTest `mods` (`tests/mods/mods_test.cpp`: RFC 8032 vectors, a signature from the Python tool, manifest rules,
trust, order, conflicts, overlay), `python3 tools/mods/test_aiverse_mod.py`, `python3 tests/mods_mcp.py`.

## GPU twin

`engine/mods/Ed25519.h` and `engine/mods/Mods.h` are `GPU-TWIN: exempt` (catalog rows `mods.signature`, `mods.resolve` in `engine/compute/ComputeTwinCatalog.h`): they check a few signatures and resolve a few files once at start-up. That is control and I/O, not bulk computation.
