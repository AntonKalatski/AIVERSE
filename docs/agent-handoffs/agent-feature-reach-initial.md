# agent-feature-reach — initial handoff

Issue #443 (VirtualMaestro): the Operator's own words rarely reach the engine's ready features. The owner chose the two
cheapest measured steps; the other options in the issue (glossary, skill-catalog MCP operation, wizard warning) stay open.

## Changes

- `tools/skills/catalog.py`: `STOP_WORDS` (Russian and English function words). They are dropped from every entry's
  keywords when the catalog is generated and from query words in `search()`. Before, phrase aliases split on spaces
  turned "по", "of", "не", "можно", "add" into 4-point keys that pushed unrelated skills to the top.
- `skills/catalog.json`: regenerated; function-word aliases removed from 10 entries.
- `apps/editor/core/WizardAgent.cpp`: step 3 of `WIZARD_TASK.md` now says to call `rules_schema` without a path and
  configure a ready data block before writing Lua. The issue measured this line at 4 of 4 bosses on `encounters`
  (2 of 4 without it).
- `skills/workflow/aiverse-game-wizard/SKILL.md`: step 7, the same rule for agents using the skill.
- `docs/game-wizard.md` in all 9 languages: mechanics are a ready data block first, Lua only where none exists.

## Evidence

- `python3 tests/skills/catalog_test.py`: passed.
- `python3 tools/skills/catalog.py search "можно ли добавить босса по фазам"`: `aiverse-boss-encounters` first.
- `g++ -std=c++20 -fsyntax-only -I. apps/editor/core/WizardAgent.cpp`: passed.
- Not run: the issue's corpus measurement and a Studio wizard agent session; Mac quick gate pending.

## Next

Remeasure catalog top-3 on the issue's corpus if the author can rerun it.
