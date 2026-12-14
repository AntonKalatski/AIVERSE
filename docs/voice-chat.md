# Voice chat in multiplayer (VOICE, 4.2.0)

Status: **landed in 4.2.0 work — V1 (codec, DSP, jitter buffer), V2 (datagrams, relay, server), V3 (capture, playback, InputFlow), V4 (microphone permission, game.json), V5 (GPU twin, budget), V6 (standalone relay, voice tokens, Lua) in main; V7 (client, MCP, Studio, skill) in main**. Target release 4.2.0. Manifest `docs/features/voice-chat.json`,
roadmap item `network/voice-chat`.

Players talk to their team, to everyone or to whoever stands nearby. The voice of a nearby player comes from their
character in 3D. Noise suppression, voice activity detection, push-to-talk and mute work on every platform the engine
ships to: macOS, Windows, Linux, Android, iOS and the web build.

Voice is **presentation only**. It never enters the simulation, never feeds an authoritative ECS system, uses float and
its own clocks, and works the same way in the float and the deterministic numeric modes (lockstep, rollback,
authoritative server). Nothing here is genre code: a strategy lobby, a shooter squad and a co-op puzzle use the same
module with different channel rules in data.

## What already exists (reuse, do not rewrite)

| Piece | Where | Used for |
|---|---|---|
| Audio device, mixer, 3D attenuation, reverb sends | `engine/audio/` (miniaudio) | playback of remote voices as streaming mixer voices; capture device |
| Reliable + latest-only UDP, secure UDP, WebSocket, loopback, simulated mobile network | `engine/net/Udp.cpp`, `SecureUdp.cpp`, `WebSocket.cpp`, `Loopback.cpp`, `SimNet.*` | voice transport; loss/jitter tests on a virtual clock |
| Match server and extensions | `engine/net/server/Server.*`, `ServerExtension.h` | the voice relay runs as a server extension inside `aiverse_server` |
| Online backend 4.1 (accounts, matchmaking, parties) | `tools/online/server.py`, `engine/net/online/Online.h` | voice room tokens, lobby/party voice, block lists, reports |
| InputFlow, voice commands | `engine/platform/input/`, `VoiceInput.h` | push-to-talk, mute and channel actions; rebinding |
| Compute twin catalog | `engine/compute/ComputeTwinCatalog.h` | GPU twin of the noise suppressor, exemptions with reasons |

There is no codec, no capture path, no jitter buffer and no voice routing in `main` today.

## Architecture

```
mic ─► capture (miniaudio / AudioWorklet) ─► DSP: high-pass ─► AGC ─► noise suppression ─► VAD
    ─► gate (open mic | push-to-talk | muted) ─► Opus encode (20 ms, VOIP, in-band FEC, DTX)
    ─► VoicePacket ─► Conn::sendDatagram ─► server VoiceRelay (routing, mute/block, rate limit)
    ─► listeners: per-speaker jitter buffer (adaptive) ─► Opus decode / FEC / PLC
    ─► mixer stream voice: 2D (team, all, direct) or 3D on the speaker's entity (proximity)
```

* **Module.** `engine/voice/`, CMake target `AIVERSE::voice`, opt-in per game (`game.json` `"voice": {...}`). The
  engine does not include `libraries/`. A game without the key links nothing and asks for no microphone permission.
* **Codec.** libopus 1.5.x vendored in `third_party/opus` (BSD-3, listed in `third_party/notices.json`), built from the
  same sources for native and Emscripten. Mono 48 kHz, 20 ms frames, VOIP application, 16–32 kbit/s, in-band FEC
  sized from measured loss, DTX on silence. DNN extensions (DRED, OSCE) stay off to keep the build small.
* **DSP.** Own code in `engine/voice/dsp/`: one-pole high-pass, AGC with a limiter, spectral noise suppression
  (STFT, noise-floor tracking with minimum statistics, gain smoothing to avoid musical noise), VAD on energy plus
  spectral flatness with hangover. Echo: the platform canceller where it exists (iOS voice-processing I/O, Android
  `AcousticEchoCanceler`, browser `echoCancellation`), otherwise speaker-aware ducking of the capture gate. A full
  software AEC is out of scope for 4.2.0 and named as a follow-up.
* **Packet.** `VoicePacket { speaker, channel, seq u16, timestamp u32, flags (end of talk, FEC), opus payload }`,
  about 60–110 bytes per 20 ms.
* **Transport.** A new unreliable, unordered datagram kind on UDP and secure UDP (`Conn::sendDatagram`, default falls
  back to `send` on ordered transports such as WebSocket, where the jitter buffer drops late frames). Voice never
  shares the reliable command stream and can never delay simulation input.
* **Relay.** `VoiceRelay` server extension: channels `team`, `all`, `proximity` (distance from the listener pose that
  clients send at a low rate; server positions are used when the game runs an authoritative server), `direct`
  (whisper) and custom channels declared in data. Server-enforced mute and block lists, per-speaker rate limit and
  payload cap, talk permission per role (spectators, muted players). The relay never decodes audio and never records.
  A standalone relay (`aiverse_voice`) serves lobbies and parties outside a match.
* **Playback.** Each remote speaker is a streaming mixer voice. Proximity voices attach to the speaker's Entity and use
  the existing 3D attenuation, occlusion and reverb sends; team and direct voices are 2D. Per-player volume, local
  mute, ducking of game audio while someone talks.
* **Control.** InputFlow actions `Voice.PushToTalk`, `Voice.ToggleMute`, `Voice.CycleChannel` in their own
  owner-scoped context, canceled on focus loss. Modes open mic (VAD), push-to-talk, muted. Settings (mode, device,
  volumes, sensitivity, muted players) persist in user settings, not in saves.
* **UI.** Speaking indicators and a mic level meter exposed to RmlUi data models; a settings page template.
* **Online.** The online backend issues signed voice-room tokens bound to a match or party; block lists and reports
  go through the existing moderation path.
* **Privacy.** Microphone opens only when voice is enabled and the player agreed; mobile permission strings come from
  `game.json`; no server-side recording; voice data never written to replays.

## Using it (native API)

Targets: `AIVERSE::voice` (codec, DSP, jitter buffer), `AIVERSE::voice_chat` (client session with microphone and the
engine mixer, Lua table), `aiverse_voice_relay` (routing only; the match server links it), `AIVERSE::voice_relay_server`
(standalone relay and its client, native only).

```cpp
#include "engine/voice/VoiceChat.h"
#include "engine/voice/VoiceChatInput.h"
#include "engine/voice/VoiceNetLink.h"      // VoiceLink over net::NetClient

// Server: ServerConfig::voice = true (or "voice": {"enabled": true, "proximityRadius": 30} in the server config).
voice::VoiceChat chat(&audio, voice::voiceLinkFor(netClient), settings, netClient.clientId());
chat.loadSettings(savedText);                 // mode, channel, device, volumes, mutes
chat.startCapture();                          // only after the player agreed; false + captureError() otherwise
voice::installVoiceChatInput(flow); voice::activateVoiceChatInput(flow);
voice::VoiceChatInput voiceInput;
// every frame
auto events = flow.update(dt);
voiceInput.apply(flow, events, chat);         // Voice.PushToTalk / Voice.ToggleMute / Voice.CycleChannel
chat.setListenerPose(me.x, me.y, me.z);       // proximity channel: the relay picks listeners by distance
chat.setSpeakerPosition(clientIdOf(entity), pos.x, pos.y, pos.z);   // 3D voice from that character
chat.update(dt, net::nowMs());
for (auto& s : chat.speakers()) ui.setSpeaking(s.id, s.speaking);
```

`AudioEngine::playFeed` (engine/audio/AudioFeed.h `PcmFeed`) is the general live-stream voice the session uses;
`AudioCapture` is the microphone (miniaudio capture on every backend, `openSource()` + `push()` for tests).

## Lobby, party and voice outside a match

- **Lobby / room voice** needs nothing extra: with `ServerConfig::voice` the match server puts every human slot and
  spectator of a room into the relay as soon as they join it, before and during the match (`ServerVoice.cpp`).
- **Party voice, voice between matches, games without the AIVERSE match server**: the standalone relay
  `aiverse_voicerelay` (`apps/voicerelay`, library `AIVERSE::voice_relay_server`, `engine/voice/VoiceRelayServer.h`).
  Voice tokens are match tickets (`engine/net/MatchTicket.h`) signed with the relay's key: `matchId` is the voice room
  (party id), `slot` the team inside it, `playerId` the account; `compatHash = voiceCompatHash()` keeps voice tickets and
  battle tickets apart. Clients connect over secure UDP (encrypted, survives NAT rebinding), get a Welcome with their
  member id, and the shared `VoiceRelay` routes as in a match. Reconnecting with the same ticket keeps the member id;
  `kick()` / `setServerMuted()` are operator calls, never reachable from clients. Room size is capped (`maxRoomSize`).

```sh
aiverse_voicerelay keygen > relay.key                       # share with whoever issues tickets (the game's backend)
aiverse_voicerelay serve --key-file relay.key --port 27030
aiverse_voicerelay ticket --key-file relay.key --room 42 --player alice --team 1 --address relay.example.com:27030
```

```cpp
#include "engine/voice/VoiceRelayServer.h"
// backend: net::ClientTicket t = voice::issueVoiceTicket(relayKey, partyId, accountId, team, "relay.example.com:27030", 4h);
voice::VoiceRelayClient relay(net::connectSecure(ticket));
voice::VoiceChat chat(&audio, relay.link());
// every frame
relay.update(net::nowMs()); chat.setLocalId(relay.localId()); chat.update(dt, net::nowMs());
```

The online backend issues these tickets for its parties (`POST /v1/party/voice`, `docs/online-backend.md#parties`) and
the game client joins the party room by itself outside matches; any other issuer with the key works too (the CLI above,
a game server, `issueVoiceTicket`). Team 0 is issued as team 1: match tickets need a non-zero slot, and one team means
the Team channel is the whole room.

## Lua

`engine/voice/VoiceChatLua.h` opens the `voice` table in the UI / client Lua state (never the simulation):
`available`, `mode`/`setMode("open"|"ptt"|"muted")`, `pushToTalk(held)` for on-screen buttons, `channel`/`setChannel`,
`talking`, `micLevel`, `speakers()`, `mute`, `block`, `whisper`, `setVolume`, `setOutputVolume`, `permission`,
`requestPermission`, `saveSettings`, `loadSettings`. The session is looked up on every call, so the table works across
sessions starting and stopping.

## In the game client, editor, MCP and Studio

- **Game client** (`apps/client/ClientVoice.*`): game.json `"voice": true` (or `{"enabled": true, "mode": "ptt", "channel":
  "team", "microphoneReason": "..."}`) creates a session whenever the client is online on a server with voice (lobby rooms
  and matches) and drops it with the connection. Keys and pads go through the client's own InputFlow owner (context
  `VoiceChat`), never while a text field has focus; on phones the microphone and voices stop in the background. The
  microphone opens once the platform permission is granted. Player settings persist in `userDataDir()/voice.cfg`; until
  then game.json `mode` / `channel` are the defaults. UI Lua gets `voice.*`. Packaging links Opus and adds the microphone
  permission only for games with voice (`AIVERSE_CLIENT_WITH_VOICE`, set by aiversebuild).
- **MCP** (`apps/editor/core/VoiceOps.cpp`): `voice_get`, `voice_set` (validated, one History step, `expectedVersion`),
  `voice_simulate` (offline: synthetic talker in noise -> real DSP + Opus -> VoiceRelay with simulated peers -> lossy
  network -> jitter buffers; routing, noise reduction, bitrate, FEC / concealment, optional WAVs). Test: CTest `voice_mcp`.
- **Studio**: panel **Voice Chat** (Gameplay group, on demand) runs the same ops.
- **Skill**: `skills/network/aiverse-voice-chat/SKILL.md`.
- Devlog frame: `tests/voice/voice_capture.py` renders `voice_simulate` output (spectrograms of microphone, sent, heard).

## GPU twins

| Algorithm | Twin | Check |
|---|---|---|
| `voice.denoise` spectral noise suppression (per-bin minimum statistics + Wiener gain, `denoiseBinUpdate`) | `engine/voice/GpuDenoise.h`: one thread per (stream, bin) runs a batch of hops; FFTs stay with the caller. For batches (server/offline cleanup, Studio previews); the client's own microphone stays on the CPU (about 0.2 ms per 20 ms frame) | Tolerance: max gain error 1e-4, max relative state error 1e-3 after 64 hops (`tests/render/compute_gpu_voice_fixture.h`); measured 0 on lavapipe and llvmpipe GLES |
| Opus encode/decode | none | `GPU-TWIN: exempt — third-party bitstream codec with sequential range coding on 20 ms frames; latency-bound` |
| Jitter buffer, VAD, AGC, packet routing | none | control code, out of scope of the twin rule |

Budget (V5, `testBudget` in `voice_core`, Linux x86_64 Release): own chain HPF+denoise+VAD+AGC+Opus encode 214 us per 20 ms frame (1.1%), each remote speaker (jitter buffer + decode) 15 us (0.08%), zero heap allocations per frame after warm-up on both paths. The test fails above 4 ms / 2 ms or on any allocation in the send chain.

## Stages

| Stage | Content | Acceptance |
|---|---|---|
| V0 | This plan, manifest, roadmap item 4.2.0, site update | `check_feature.py` shape, `build.py check` |
| V1 | `third_party/opus`, `engine/voice` core: frames, DSP chain, codec wrapper, packet format, jitter buffer with FEC/PLC | CTest on WAV fixtures: SNR gain of the suppressor, VAD accuracy, round trip at 0/10/20 % loss and 80 ms jitter |
| V2 | Datagram kind in UDP/secure UDP/loopback/SimNet, `VoiceRelay` extension, channels, mute/block, rate limit | CTest over SimNet: routing matrix, block enforced server-side, no effect on input latency |
| V3 | Capture and playback in `engine/audio`, 2D/3D speaker voices on entities, ducking, InputFlow actions, settings persistence | headless test with null device + capture file; InputFlow regression for PTT cancel on focus loss |
| V4 | Web: AudioWorklet capture, permission flow, opus in wasm, WebSocket path; Android/iOS permissions and platform AEC | web smoke in Chromium with fake media stream; Android/iOS via coordinator |
| V5 | GPU twin `voice.denoise`, compute catalog entry, performance budget (CPU per speaker, allocations in the hot path) | twin parity test on lavapipe; measured budget in the handoff |
| V6 | Voice tokens (match tickets with `voiceCompatHash`), party/lobby voice, standalone relay `aiverse_voicerelay`, Lua API | CTest `voice_chat`: relay over SimNet secure UDP (rooms, teams, refusals, reconnect, kick), Lua table; online backend issues tickets after it lands |
| V7 | Native API docs, skill `skills/net/aiverse-voice-chat`, MCP tools, Studio panel (mic meter, loopback, simulated peers), sample, captures, web demo, devlog | `check_feature.py --ready`, MCP audit, real captures |

Landing in `main` happens by the user's decision, as a squash with a devlog entry and the roadmap item flipped to done.

## Jitter buffer fix after the Mac gate (2026-12-13)

The Mac quick gate failed `voice_core` at 10 % loss / 80 ms jitter (correlation 0.749, 127 late packets). Two causes:
the test drew its network schedule and signals from `std::uniform_*_distribution` / `std::normal_distribution`, whose
output differs between libstdc++ and libc++, so Mac ran a different schedule; and that schedule exposed a real buffer
weakness: the playout delay was fixed when a talk spurt started, so a jitter estimate that grew later never moved it,
and the RFC 3550 mean-deviation estimate underrates wide jitter. Now each late packet raises the target by one frame
(decays one frame per 10 s without late packets), playout holds one concealed frame when the frame due is missing and
less playout time than the target is queued, the over-queue drop compares playout time (gaps included) rather than the
packet count, and FEC-recovered frames no longer count toward the silence timeout. The test uses its own portable
generator and runs 8 network schedules per lossy case (checked locally on 40: min correlation 0.921 at 10 %, 0.886 at
20 %, no late packets above 5 %).
