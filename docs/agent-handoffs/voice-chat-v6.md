# voice-chat — V6 handoff (standalone relay, voice tokens, Lua)

Branch `claude/project-thread-lou7fx`, stage commit `cd29c907` (full SHA in `docs/evidence/voice-chat-v6-cd29c907.json`).

## What changed
- `engine/voice/VoiceRelayServer.{h,cpp}` (target `aiverse_voice_relay_server`, alias `AIVERSE::voice_relay_server`,
  native only): `VoiceRelayServer` on `net::SecureListener`; voice tokens are match tickets with
  `compatHash = voiceCompatHash()` (`matchId` = voice room / party, `slot` = team, `playerId` = account), issued with
  `issueVoiceTicket()`. Welcome message gives the member id; reconnect with the same ticket keeps it; `maxRoomSize`
  refusal at the handshake; operator-only `kick` / `setServerMuted`. `VoiceRelayClient` owns the connection and answers
  `link()` for `VoiceChat`.
- `apps/voicerelay/main.cpp` -> executable `aiverse_voicerelay` (`keygen`, `serve`, `ticket`), desktop/server platforms.
- `engine/net/Protocol.*`: `VoiceOp::Welcome = 8` (relay -> client); the match server ignores it from clients.
- `engine/voice/VoiceLink.h`: `VoiceLink` moved out of `VoiceChat.h` (relay code does not pull audio headers).
- `engine/voice/VoiceChatLua.{h,cpp}`: Lua table `voice` for the UI/client state (list in the header and docs/voice-chat.md).
  In `aiverse_voice_chat`; needs `engine/platform/Microphone` from `aiverse_runtime` when used.
- Lobby voice: already covered by the match server (room members are relay members from the moment they join).
- docs/voice-chat.md: sections "Lobby, party and voice outside a match" and "Lua"; V6 row updated.

## Tests (real, Linux x86_64 gcc Release)
Evidence `docs/evidence/voice-chat-v6-cd29c907.json` (exit 0): voice_core, voice_net, voice_chat incl.
`testStandaloneRelay` (SimNet secure UDP, wifi preset: team channel bob 118 frames, other team / other room 0; All channel
bob 75 / dave 71 / carol 0; battle ticket and 4th member of a 3-room refused; reconnect keeps id; kick) and `testLua`.
`aiverse_voicerelay` smoke: keygen, ticket, serve on a free loopback port, stops on SIGINT.
`aiverse_net_tests` 394 checks, 1 failed: the known IPv6 `[::1]` part (no IPv6 in this container), not a regression.
Not run: Mac quick gate, Windows build of the relay app, real Internet relay.

## Not done here (honest scope)
- The online backend (branch of the online-backend feature, not in `main`) does not issue voice tickets yet: it should call
  `issueVoiceTicket` for its parties once it lands. No change was made on that branch.
- The game client app (`apps/client`) does not create a VoiceChat session or open `voice.*` yet: planned for V7 with the
  sample, Studio panel and captures. Web capture (miniaudio Web Audio backend + browser permission) is unverified.

## Next
V7 — client integration (game.json "voice" -> session in apps/client, `voice.*` in ClientScript), skill
`skills/net/aiverse-voice-chat`, MCP tools, Studio panel (mic meter, loopback, simulated peers), sample, captures, web check.
