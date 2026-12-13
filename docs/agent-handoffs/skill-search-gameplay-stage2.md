# skill-search-gameplay — stage 2 (#443 rerun follow-ups)

Commit: de05a1fa (branch issue443-s2, squashed to main).

## What changed
- `engine/game/Encounters.{h,cpp}`, `engine/game/GameCore.cpp`: phase / enrage `damage` also multiplies the boss's
  weapon hits via `Stat::Damage` (`Encounters::damageMul`, `hasDamage`). Per boss `"weaponDamage": false` keeps
  weapon hits unchanged. The disabled module stub returns 1.
- `apps/editor/core/SimTools.cpp`, `engine/game/Script.h`: `simEventName/ByName/Names` fall back to the Lua event
  names (`script::simEventName/Type`) for events after `kEvFortified`; `match_run {events:["boss_enraged"]}` works and
  event counts no longer lump those events under "".
- `tools/skills/catalog.py list --short`, MCP `skill_list {domain?}` (`apps/editor/core/PackageOps.cpp`): one
  "id: first clause of the summary" line per skill (330 lines, ~20 KB).
- Wizard step 3 (`WizardAgent.cpp`) and `skills/workflow/aiverse-game-wizard/SKILL.md`: skill_intent, then skill_list +
  own choice, then skill_read. Docs: docs/encounters.md, docs/game-format.md (en/ru), boss-encounters skill.

## Evidence
- Driver over tests/tests_encounters.inc + event-name check, linked against the Linux Release libaiverse_game /
  libaiverse_editor_core: 15 cases, 110 checks, 0 failed (incl. new encounters_boss_weapon_damage_opt_out and the
  Stat::Damage == 1.5 check in phase 2).
- `python3 tests/skills/catalog_test.py`: all sections pass incl. "Skill short list passed"; `catalog.py check` OK.
- The full aiverse_tests binary (new editor_sim_event_names_cover_boss_events) was not built here.

## Next
- Reporter reruns the boss idea; then decide whether to close #443.
