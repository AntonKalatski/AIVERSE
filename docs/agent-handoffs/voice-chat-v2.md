# voice-chat — V2 handoff (datagrams, relay, server)

Branch `claude/project-thread-lou7fx`, stage commit `479921e3` (full SHA in `docs/evidence/voice-chat-v2-479921e3.json`).

## What changed
- `engine/net/Conn.h`: `sendDatagram`/`recvDatagram` (default: no datagram path), `kMaxConnDatagram` 1100, `DatagramInbox`;
  `LoopbackOptions.datagrams` / `datagramLossPercent`.
- UDP: `PacketKind::Datagram = 5` (old peers reject the kind and ignore it); secure UDP: inner `kDatagram = 5`, sealed like
  every packet, replay window applies; loopback: unordered with per-datagram jitter and optional loss.
- `Protocol.h`: `Msg::Voice`, `Msg::VoiceControl` (client->server), `Msg::VoiceRelayed` (server->client), `VoiceControlMsg`
  (Mute, Block, Whisper, Pose in cm, ClearPose, Subscribe, ServerMute), `encodeVoiceMessage`.
- `NetClient`: `sendVoice` (datagram, else `Msg::Voice`), `recvVoice` (both paths), `voiceControl`.
- `engine/voice/VoiceRelay.*` in the codec-free target `aiverse_voice_relay` (the match server links it, not Opus).
- Server: `ServerConfig::voice` (+ `"voice"` config key), `ServerVoice.cpp`: membership synced from rooms each update
  (slot team from `MapInfo::slotTeams`, spectators flagged), datagram and fallback routing, ServerMute only from the room host.

## Tests (real, Linux x86_64 gcc Release)
Evidence `docs/evidence/voice-chat-v2-479921e3.json` (exit 0): `aiverse_voice_tests`, `aiverse_voice_net_tests`,
`aiverse_battle_tests` (136 checks, 0 failed — secure transport regression).
`aiverse_net_tests`: 394 checks, 1 failed — `transport_udp_survives_packet_loss` IPv6 part (`udp [::1]`): this container has no
IPv6 (`socket(AF_INET6)` fails with EAFNOSUPPORT); the IPv4 part passed 300/300. Environment limit, not a regression; recheck on Mac.
Not run: Mac quick gate, Windows, Android, iOS, web.

## Next
V3 — capture (miniaudio capture device) and playback of remote speakers as mixer stream voices (2D / 3D on the speaker's
entity), ducking, InputFlow actions Voice.PushToTalk / ToggleMute / CycleChannel, settings persistence, headless test.
