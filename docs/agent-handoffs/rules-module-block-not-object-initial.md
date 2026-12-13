# Rules: a module block that is not an object is a loader error, not silently off

Base: main at ec27ae693c. Branch `fix/encounters-block-not-object`, code commits 3a6e9593c76b3bb7cb5efef25940484954f8c817 and 5aa7366f401ac98030d41e1bc3db490e565ab0dc (the rules-load test cases carry a minimal type).

## Problem

The parsers of the rules blocks `encounters`, `topDown`, `arsenal`, `careers` and `commerce` (`Encounters::parse`, `DirectControl::parse`, `Arsenal::parse`, `Career::parse`, `Commerce::parse`) treat a value that is not an object as "no block".
- The editor/MCP op `rules_set` stores `value` as given. When an agent sends the block as a JSON text inside a string, `rules.json` gets a string.
- `game::loadRules` accepts it, `rules_set` answers ok, and the whole module is silently off.

Found in the issue #443 boss runs: an agent lost its `encounters` block this way and rebuilt the boss enrage in Lua.

## Change

`game::loadRules` in `engine/game/GameData.cpp` throws "<block>: expected an object" when one of these five keys is present, not null and not an object. `null` still means no block (map rules use `null` to drop a block).

`rules_set` already rolls back and returns "rules rejected by the loader: ..." when `loadRules` throws. Match start (`GameCore::setup` calls `loadRules`) fails with the same readable error.

Tests, all in the `aiverse_tests` binary:
- `tests/tests.cpp` `TEST(aiverse_rules_load)`: each of the five blocks with `null` loads; a JSON string, `false`, `[]` and `3` each throw exactly "<block>: expected an object".
- `tests/tests_encounters.inc` `TEST(encounters_rules_parse_and_errors)`: `"encounters": null` gives an inactive block; a string, `true`, `[]` or `3` block fails simulation setup with that message.
- `tests/tests_rules_split.inc`: `rules_set` path `encounters` with a JSON string value returns an error containing "encounters: expected an object", and neither `project.rulesJson` nor `rules.json` gains the key.

## Verification

- Windows MSVC, `aiverse_tests`: Release build on 5aa7366f40: `aiverse_rules_load` 24 checks, `encounters_rules_parse_and_errors` 22 checks, `rules_split_editor_saves_back` 13 checks, all pass. The full `aiverse_tests` binary with both PRs #548 and #549 applied: 279725 checks, 0 failed. Before the fix the same `rules_set` call through `aiversemcp` answered ok and stored the string.
- Linux fork verify run 49096815308 (with PR #550 merged, because upstream main does not build on Linux with -Werror without it): Linux gcc and clang build pass, `aiverse_tests` passes on both (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49096815308).

## Not run

- macOS and the Mac quick gate.

## Next step

Fill in the test evidence above, then mark the PR ready. The Mac quick gate is asked of the project owner.
