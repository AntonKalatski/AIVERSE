---
name: aiverse-voice-chat
description: Add voice chat to an AIVERSE multiplayer game (team, all and positional proximity voice, push-to-talk, mute/block, noise suppression, Opus) in lobbies, matches and parties; game.json "voice", server "voice" config, the standalone relay aiverse_voicerelay with voice tickets, Lua voice.*, voice_* MCP ops and the Studio Voice Chat panel.
---

# Voice chat

Read `docs/voice-chat.md` first. Code: `engine/voice/` (codec, DSP, jitter buffer, relay, client session), the client host
`apps/client/ClientVoice.*`, the standalone relay `engine/voice/VoiceRelayServer.*` + `apps/voicerelay`.
Voice is presentation only: it never enters a tick, command, replay, save or checksum, and it uses float and wall-clock
time freely. Do not write a second codec, mixer path or input resolver: reuse `VoiceChat`, `VoiceRelay`, InputFlow.

## Turn it on for a game (data only)

1. `voice_get`: the current game.json `"voice"`, what it resolves to, the InputFlow actions and what else is needed.
   Keep its `version`.
2. `voice_set` with `{"enabled": true, "mode": "ptt"|"open"|"muted", "channel": "team"|"all"|"proximity",
   "microphoneReason": "..."}` and `expectedVersion`. Packaging then adds `NSMicrophoneUsageDescription` (iOS / macOS),
   `RECORD_AUDIO` (Android) and links Opus only for games with voice (`AIVERSE_CLIENT_WITH_VOICE`).
3. Server: the lobby / match server config needs `"voice": true` or `{"proximityRadius": 30, "maxPacketsPerSec": 60,
   "spectatorsTalkToPlayers": false}`. Room members (lobby and match) are relay members automatically.
4. Check routing and quality offline: `voice_simulate` with `channel`, `peers` `[{name, team, x, y, z}]`, `lossPercent`,
   `jitterMs`, `noiseDb`; read `hearsSpeaker`, per-listener `framesHeard` / `fec` / `concealed`, `noiseReductionDb`,
   `bitrateKbps`; `includeAudio` returns WAVs (microphone, sent, heard) to listen to.
5. Studio: panel **Voice Chat** (Gameplay group, opens on demand) runs the same ops.

## Party voice / voice outside a match

- Run `aiverse_voicerelay serve --key-file relay.key --port 27030` (`keygen` makes the key).
- The game's backend issues one ticket per player: `voice::issueVoiceTicket(key, partyId, accountId, team, address, ttl)`
  (or `aiverse_voicerelay ticket ...` for tests). `matchId` = room, `slot` = team; `voiceCompatHash()` keeps voice and
  battle tickets apart. Client: `VoiceRelayClient relay(net::connectSecure(ticket)); VoiceChat chat(&audio, relay.link());`
  then each frame `relay.update(now); chat.setLocalId(relay.localId()); chat.update(dt, now)`.
- Moderation is operator-only: `kick`, `setServerMuted`. Clients can mute (listener side) and block (two-way).

## Game UI (Lua, client state only)

`voice.available()`, `voice.speakers()` (id, speaking, level, channel, muted, volume, positional), `voice.mute(id, on)`,
`voice.block(id, on)`, `voice.whisper(id)`, `voice.setMode`, `voice.setChannel`, `voice.pushToTalk(held)` for on-screen
buttons, `voice.permission()` / `voice.requestPermission()`, `voice.micLevel()`, `voice.saveSettings()`.
Proximity voice in 3D: the native game maps server client ids to entities and calls `chat.setSpeakerPosition(id, x, y, z)`
and `chat.setListenerPose(...)` (the relay picks listeners by distance).

## Input

Context `VoiceChat` (own InputFlow owner in the client): `Voice.PushToTalk` (V, gamepad D-pad down; held),
`Voice.ToggleMute` (F7), `Voice.CycleChannel` (F9). Rebind through InputFlow, never with raw key checks. Focus loss
cancels push-to-talk and sends the end-of-talk marker.

## Verify

CTest `voice_core` (DSP, codec, jitter, budget), `voice_net` (datagrams, relay, server), `voice_chat` (session, InputFlow,
server, standalone relay, Lua), `voice_mcp` (ops), GPU twin `voice.denoise` in `compute_gpu_vulkan` / `compute_gpu_gles`.
On the cloud container IPv6 is missing: `net_tests` `[::1]` failures are environmental.
