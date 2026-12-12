# skill-search-gameplay — initial handoff

Owner: agents
Branch/SHA: claude/project-thread-mm3bcr-intents @ ad00e8e9c8ad923a3b9f2e693653ab937aec9f84
Issue: #443 (remaining options after 7ae192f0 and 8129f0bc, from the reruns in the issue).

## What changed

- `tools/skills/intents.json`: 10 gameplay intents (save-game, loot-drops, inventory-crafting, building-placement,
  bots-ai-opponents, economy-shop, boss-fight, leaderboard-social, quests, sound-music), Russian and English.
  first-person-camera no longer matches walking words alone (`ходьб`, `ходить`, `walkable`, `walk around`).
  Risky stems narrowed (`бот`, `инв`, `coin`, `drop`, `stack`, `placement`).
- `tools/skills/catalog.py search`: words inside skill ids count as aliases (`behavior tree` -> aiverse-behavior);
  ties break by the number of matched query words before the id; intent order weighs owners 30 / 25 / 20.
- `catalog.py plan "<text>"`: roots only from the top 3, at least half the best score, and named by an intent
  or matching at least half the request's words; otherwise the existing "no unambiguous match" error.
- Wizard: `planGame` adds `fit` (good / weak / none / no-idea / chosen) and a `warning` when no template fits;
  shown in the editor wizard and written into WIZARD.md for the agent. `WIZARD_TASK.md` step 3, the game-wizard skill
  and docs/game-wizard.md (all 9 languages) say to use `skill_intent` / `skill_search` when unsure and that
  `encounters` bosses steer only monster players' units and creeps (docs/encounters.md).

## Evidence (real runs in this container)

- `python3 tests/skills/catalog_test.py`: all sections passed, including the new gameplay wordings, walking-word
  negatives, tie order and the plan threshold. `catalog.py check`: 319 skills, 25 intents.
- The three made-up walking requests from the issue no longer match first-person-camera; "топот при ходьбе и
  саундтрек" now ranks aiverse-audio.
- `planGame` through a small driver linked against the rebuilt `aiverse_editor_core`: "zzqx vvbk" -> fit none with
  warning; zombie colony -> lastcolony good; StarCraft -> starfall good; farm idea -> none with warning; empty ->
  no-idea; genre laneclash -> chosen. The tests_editor checks added for this were not run (editor tests are off in
  this tree).

## Not measured

- The issue's 200-request corpus is not in the repository, so level 1 / 2 / 3 numbers were not rerun here. The
  reporter offered to rerun with new wordings for the same topics.

## Next

Land with target 4.1.0; ask the reporter for a rerun in #443.
