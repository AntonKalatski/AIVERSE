# online-backend O2-O3 — Lua, MCP, Studio, skill, docs

Owner: network. Branch: claude/project-thread-ukzvkn. Stage commit: 6b231e5f (O1: 9c11b351); merged with main at c47c839c and re-tested there (evidence *-c47c839c).

## What changed
- `engine/net/online/OnlineLua.h/.cpp` (`aiverse_online_lua`): `OnlineHost` (game.json `online` block with the
  https-or-localhost rule, session and device secret in the player's data folder as owner-only files and bound to the
  server URL, 2 s match poll, auto-join through `GameClient::joinBattle`, per-slot revision memory) and the `online`
  Lua table (sign-in, register/link, saves, match_files upload/download as `match-<slot>`, leaderboards, client scores,
  queue / match / cancel / rating / compatKey; `game.on("online")` events).
- Game client: `GameClient::openOnline()` in `initLua`, `online_->update(dt)` at the top of `frame`. UI previews never
  connect (the table exists, `available()` is false).
- MCP `apps/editor/core/OnlineOps.cpp`: `online_project_get/set`, `online_server_config_set/get` (writes
  `online/online.json` and `online/meta-service.json`; lockstep queues need the explicit deterministic mode).
- Studio: Online backend tool panel (gameplay group, right dock, logic workspace); native `StudioTools.h` group.
- Skill `skills/network/aiverse-online-backend`, catalog regenerated; `docs/online-backend.md`; `docs/ui-scripting.md`;
  cross-links in `docs/battle-net.md`, `docs/meta-service.md`; devlog entry `2026-12-12-online-backend`.

## Tests (Linux x64, gcc, Release, deterministic build, tested SHA 6b231e5f135129f0112aaf057c60c3a1447fae2b)
- `docs/evidence/online-backend-e2e-6b231e5f.json`: online_backend: ok (client end to end + Lua scenario).
- `docs/evidence/online-backend-mcp-6b231e5f.json`: online_mcp ok; audit_registry PASS online and tools/list.
- `docs/evidence/online-backend-guards-6b231e5f.json`: layers OK, genre unchanged (ident 0, game 0, word 5), numeric
  debt ok, skill catalog check, `aiverse_online_tests --unit` ok.
- `docs/evidence/online-backend-studio-web-6b231e5f.json`: tsc, test:dock 80 pass, test:shell 68 pass.
- Game client: `ClientScript.cpp.o` and `GameClient.cpp.o` of `aiverse_client` compile with the change.
- NOT RUN: full `AiverseGame` link and a real window, native Studio capture, macOS / Windows / Android / iOS / web,
  float build, Mac quick gate (coordinator's shared gate after merges).

## Next
Squash into main, roadmap done, regenerate the site feed and check the Site workflow.
