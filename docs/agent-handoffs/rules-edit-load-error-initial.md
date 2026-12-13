# Rules edits: report the loader error instead of every later key as unread

Base: main at ec27ae693c. Branch `fix/rules-edit-load-error`, code commit 2cbfde6ce3.

## Problem

`registerSchemaOps()` in `apps/editor/core/SchemaOps.cpp` hooks the editor/MCP operations `rules_set`, `rules_merge` and `map_validate`: after the operation it calls `lintGameData(rules, open map, &err)` and adds the result as `unknownKeys`. The hook dropped `err`.
- When the full load (Simulation setup) stops early on the open map, for example because the map still places a unit type the rules no longer have, every block after that point (encounters, scripts, commands, map entity fields) was reported as "unknown key: the loader never reads it".
- Nothing pointed at the real cause. `rules_lint` already shows the same error as `loadError`.

Seen in the issue #443 boss runs: 7 of 8 agents got this right after their first `encounters` write while reworking a template.

## Change

When `lintGameData` reports a load error, `rules_set` and `rules_merge` return `loadError` (the loader message) and no `unknownKeys`. `map_validate` adds nothing, because its own validation already lists the loader error.

`tests/tests_rules_split.inc` has a new test, `rules_edit_reports_load_error_not_unread_keys`, in the `aiverse_tests` binary: a copy of the skirmish template whose `maps/valley.json` gets an entity of the unknown type "ghost". After `map_open`, `rules_set` of `supplyCap` 150 returns no error, a `loadError` that names "ghost" and no `unknownKeys`; the `map_validate` issues name "ghost" and none says "never reads".

## Verification

- Windows MSVC, `aiverse_tests`: Release build (this change on top of PR #548 head 5aa7366f40, same build tree): `rules_edit_reports_load_error_not_unread_keys` 4 checks and `rules_split_editor_saves_back` 13 checks pass. The full `aiverse_tests` binary with both PRs #548 and #549 applied: 279725 checks, 0 failed. Before the fix, the same sequence through `aiversemcp` (a type removed while the open map still places it, then `rules_set`) answered ok with `encounters`, `scripts`, `commands` and map entity fields as "the loader never reads it" and no load error, while `rules_lint` showed `loadError`.
- Linux fork verify run 49096818562 (with PR #550 merged, because upstream main does not build on Linux with -Werror without it): Linux gcc and clang build pass, `aiverse_tests` passes on both (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49096818562).

## Not run

- macOS and the Mac quick gate.

## Next step

Fill in the test evidence above and mark the PR ready. The Mac quick gate is asked of the project owner.
