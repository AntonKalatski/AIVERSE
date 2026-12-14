# online-backend O1 — reference server and AIVERSE::online client

Owner: network. Branch: claude/project-thread-ukzvkn. Stage commit: 9c11b351 (base origin/main fc3ce176).

## What exists already and is reused (not rewritten)
- Leaderboards, profiles, chat, economy: the C++ meta service and its reference host `tools/meta/server.py`. The host
  gains `Host.dispatch(player, authority, request)` (its `/rpc` path now calls it after the session lookup); the
  online server calls it as a trusted principal, so one bearer token works for `/v1` and `/rpc`.
- Match tickets: `engine/net/MatchTicket.h` through `aiverse_battle ticket` (XChaCha20 is not in Python's stdlib).
- Battle allocation and reports: the battle servers' signed control port (`BattleControl.h`), spoken directly in
  Python (keyed BLAKE2b-256 lines, same as `signControl`).
- Lockstep guard: compatibility keys of float builds carry `|numeric:float` (`LockstepMode.h`); lockstep queues refuse them.

## New
- `tools/online/server.py` + `tools/online/db/001_online.sql`: accounts (guest by device secret, name + password with
  scrypt, guest -> name linking keeps the account id, case-insensitive names, login throttle 5 failures / 5 min),
  cloud saves (slot names, revision compare-and-swap, slot count and size limits, sha256, numeric mode / format / build
  / label metadata), leaderboards (`GET /v1/leaderboards/<id>`, `POST .../scores`: authority credential, or the player
  when the board sets `clientScores`), matchmaking (`POST /v1/match/queue`, poll, cancel; groups by queue + exact
  compatibility key + widening rating window, snake teams, bot fill; allocate -> tickets; reports or
  `POST /v1/match/<id>/result` -> team Elo -> meta board), `authority` / `revoke` / `init` commands.
- `engine/net/online/Online.h` (`AIVERSE::online`): `OnlineClient` (platform HTTP stack, completions on `pump()`,
  `onSession` hook, redirects forbidden so the bearer token cannot leak), `saveReadable` (Archive's mode rule),
  `inspectSimulationSave`, `cloudSaveFromSimulation`, `matchTicket()`, `metaTransport()` for `meta::RemoteBackend`.

## Tests (Linux x64, gcc, Release, deterministic build, tested at 9c11b351's tree)
- `aiverse_online_tests --unit`: ok (save-mode rule, header peek v11/v15, session round trip, device secrets).
- `tests/online/online_backend_test.py` with `aiverse_online_tests`, `aiverse_battle`, `aiverse_server`,
  `aiverse_meta_service` from `$BUILD_ROOT`: `online client end to end: ok`, `online_backend: ok`. Covers config
  validation, HTTP limits (JSON, content type, body size, slot names, slot count), throttle, `/rpc` with the online
  session, guest/link/login, CAS conflict, a save of the other numeric mode refused by the deterministic build,
  lockstep queue refusing a float key, different keys never grouped, a real allocation on `aiverse_server` (control
  `status` shows the match), tickets opened with the server key (match, player, slot, compat hash), result -> 1516/1484
  -> leaderboard, client scores refused / allowed by config, `meta::Client` view over `metaTransport()`, battle reports
  through a signed fake control port (rated once; desync voids the match).
- NOT RUN: float build, Mac quick gate, Windows/Android/web clients (the platform HTTP transport is the existing
  `pack::httpRequest`; only the plain-HTTP test transport ran here).

## Next
O2: Lua `online.*` in the game client. O3: MCP `online_*`, Studio panel, skill, docs, devlog.
