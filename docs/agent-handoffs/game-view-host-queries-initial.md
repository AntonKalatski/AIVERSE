# game-view-host-queries — no-genre stage H2c (game hooks out of the view)

Owner: no-genre. Base: main 55bdde04. Branch: claude/project-thread-2wnq63.

## What changed

- `engine/view/game/GameView.h`: the forward declarations and `friend` entries for one external game's classes are
  gone. New public read-only queries for native game hosts: `lookModel(type, choice, LookModel&)` (model, fix,
  look scale), `heldAttachmentWorld(entity, weapon&, world&)` (world transform of the attachment of the held
  weapon), `muzzleWorld(entity, offset, position&)`, `entityFx()` (implemented in `GameViewDraw.cpp`).
- `GameAnimate.cpp`: the weapon overlay no longer reads game-named parameters or a fixed suffix list. The look key
  `weaponClipSets` (array of clip suffixes, parsed in `GameLook.cpp`, part of the reload-preserve check) is indexed
  by the parameter `weaponClipSet`; `weaponAiming` > 0 selects `Aim<suffix>`. Same clip choice, timing and mask as before.
- `docs/arsenal.md` documents the key, the parameters and the queries.
- Guard lowered: 320 files, ident 445, game 0, word 318.

## The external game

The only user is the GTA2 project (separate repository). It builds against an engine revision pinned in its own
engine lock from before the `modules/rts` -> `engine/game` move, so this change does not affect its current build.
When it moves its pin past this commit it must: use `lookModel` in its tow host, `heldAttachmentWorld` /
`muzzleWorld` in its bullet FX host, `entityFx()` in its resident cabin draw, rename the parameters to
`weaponClipSet` / `weaponAiming`, and add `"weaponClipSets": ["Pistol", "Smg", "Shotgun", "Rocket"]` to the hero look.

## Tests (Linux, Release)

- Built `aiverse_game_view` (GameView.h, GameViewDraw.cpp, GameLook.cpp, GameAnimate.cpp compile).
- `genre_free_engine` passes.
- NOT RUN: no automated test of the clip overlay, nothing looked at on screen, full `aiverse_tests`, Mac quick gate.
