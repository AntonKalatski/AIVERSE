# online-backend O4 — parties and party voice tickets

Owner: network. Branch: claude/project-thread-ukzvkn. Stage commits: 7aa4287a (code, tests, docs), f7d7d208 (roadmap,
devlog, manifest paths; tested SHA). Branch merged with main at 36bea203 before the stage. Not in main yet: main is
frozen until the v4.1.0 tag (coordinator, 2026-12-14); the roadmap item now targets 4.2.0.

## What changed
- `tools/online/server.py`, `tools/online/db/002_parties.sql` (schema 2, migrations applied in order): parties
  (`/v1/party`, join / ready / leave / kick / promote / code / voice), config `parties {maxSize}` and
  `voice {relays, ticketMinutes}`, CLI `--voice-tool aiverse_voicerelay --voice-key-file K`. The leader queues the
  whole party (same compatibility key for every member, party must fit a team); the matchmaker groups party batches as
  units, packs them onto teams (biggest first onto the weakest team with room; solo-only matches keep snake order);
  one member cancelling or expiring takes the party out of the queue. Voice tickets come from `aiverse_voicerelay
  ticket` for the party's room, relay chosen by room so all members share one relay.
- `engine/net/online/Online.h/.cpp`: `PartyStatus`, `VoiceTicket`, party calls; `refreshParty` adopts the party's
  match request so members poll it like their own.
- `engine/net/online/OnlineLua.h/.cpp`: party table functions, `party` events, 3 s party refresh, `partyVoice` hook
  (ticket on join, renewed before expiry, nullptr on leave), game.json `online.partyVoice`.
- `apps/client/ClientVoice.*`: `setPartyTicket`; without a match connection the voice session runs on a
  `VoiceRelayClient` to the party room (native only), reconnecting with the latest ticket. `ClientScript.cpp` wires it.
- Fix in `engine/voice/VoiceRelayServer.cpp` / `apps/voicerelay`: team 0 was issued as slot 0, which `openTicket`
  refuses, so every team-0 voice ticket was rejected; team 0 is issued as 1 now (CLI default 1). Regression check in
  `tests/voice/voice_chat_test.cpp`.
- MCP `online_server_config_set` parties / voice, `online_project_set partyVoice`; docs `docs/online-backend.md#parties`,
  `docs/voice-chat.md`, `docs/ui-scripting.md`, skill and catalog keywords, Studio panel intro.

## Tests (Linux x64, gcc, Release, deterministic build, tested SHA f7d7d208)
- `docs/evidence/online-backend-e2e-f7d7d208.json`: online_backend ok (client end to end, Lua, parties with a real
  `VoiceRelayServer` admitting both members into one room, in-process party seating / expiry / migration). Ran 5 times
  in a row green after fixing an ordering bug in the test's fake clock.
- `docs/evidence/online-backend-mcp-f7d7d208.json`: online_mcp ok, audit_registry PASS. voice_mcp passed too (ctest).
- `docs/evidence/online-backend-voice-ticket-f7d7d208.json`: voice_chat (with the team-0 check), layers OK, genre
  unchanged, numeric debt ok, skill catalog, `aiverse_online_tests --unit`.
- `docs/evidence/online-backend-studio-web-f7d7d208.json`: tsc clean, test:dock 96 pass, test:shell 100 pass.
- gcc `-Wall -Wextra -Werror` syntax-only over every changed TU (client with and without voice) clean.
- Web (emsdk 6.0.13, `CMAKE_COMPILE_WARNING_AS_ERROR=ON`, ci.yml web configure): `Online.cpp`, `OnlineLua.cpp`,
  `ClientScript.cpp`, `ClientVoice.cpp`, `GameClient.cpp` objects of `aiverse_client` compile clean.
- NOT RUN: full web link, MinGW,
  full game client link, real microphones, macOS / Windows / Android / iOS, Mac quick gate, lockstep_mcp (needs
  aiverse_headless, not built here).

## Next
After the v4.1.0 tag: squash into main, roadmap done, regenerate the site feed (`build.py feed`; `check` reports the
feed stale on the branch until then) and check the Site workflow.
