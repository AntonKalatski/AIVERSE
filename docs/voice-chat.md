# Voice chat in multiplayer (VOICE, 4.2.0)

Status: **planned, stage V0** (plan, manifest, roadmap). Target release 4.2.0. Manifest `docs/features/voice-chat.json`,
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

## GPU twins

| Algorithm | Twin | Check |
|---|---|---|
| `voice.denoise` spectral noise suppression (STFT gain) | compute shader, batched speakers/frames | Tolerance: max error and PSNR stated in the test |
| Opus encode/decode | none | `GPU-TWIN: exempt — third-party bitstream codec with sequential range coding on 20 ms frames; latency-bound` |
| Jitter buffer, VAD, AGC, packet routing | none | control code, out of scope of the twin rule |

## Stages

| Stage | Content | Acceptance |
|---|---|---|
| V0 | This plan, manifest, roadmap item 4.2.0, site update | `check_feature.py` shape, `build.py check` |
| V1 | `third_party/opus`, `engine/voice` core: frames, DSP chain, codec wrapper, packet format, jitter buffer with FEC/PLC | CTest on WAV fixtures: SNR gain of the suppressor, VAD accuracy, round trip at 0/10/20 % loss and 80 ms jitter |
| V2 | Datagram kind in UDP/secure UDP/loopback/SimNet, `VoiceRelay` extension, channels, mute/block, rate limit | CTest over SimNet: routing matrix, block enforced server-side, no effect on input latency |
| V3 | Capture and playback in `engine/audio`, 2D/3D speaker voices on entities, ducking, InputFlow actions, settings persistence | headless test with null device + capture file; InputFlow regression for PTT cancel on focus loss |
| V4 | Web: AudioWorklet capture, permission flow, opus in wasm, WebSocket path; Android/iOS permissions and platform AEC | web smoke in Chromium with fake media stream; Android/iOS via coordinator |
| V5 | GPU twin `voice.denoise`, compute catalog entry, performance budget (CPU per speaker, allocations in the hot path) | twin parity test on lavapipe; measured budget in the handoff |
| V6 | Online backend voice tokens, party/lobby voice, standalone relay, reports; Lua API | `tests/online` extension |
| V7 | Native API docs, skill `skills/net/aiverse-voice-chat`, MCP tools, Studio panel (mic meter, loopback, simulated peers), sample, captures, web demo, devlog | `check_feature.py --ready`, MCP audit, real captures |

Landing in `main` happens by the user's decision, as a squash with a devlog entry and the roadmap item flipped to done.
