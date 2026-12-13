# voice-chat — V3 handoff (capture, playback, session, InputFlow)

Branch `claude/project-thread-lou7fx`, stage commit `a60af09d`.

## What changed
- `engine/audio/AudioFeed.h`: `PcmFeed`, a lock-free single-producer/single-consumer PCM ring (network thread writes, mixer reads).
- Mixer: live feed voices (`AudioEngine::playFeed(feed, bus, params, distance, priority, duckMusic)`), never evicted by
  `makeRoom`, 2D or 3D through the existing distance/pan path; null-clip guards in SetVoice/SeekVoice/status.
- `engine/audio/AudioCapture.*`: miniaudio capture device into a `PcmFeed` (iOS `play_and_record` session), device list,
  `openSource`/`push` for headless tests.
- `engine/voice/VoiceChat.*`: `VoiceLink` (send/recv/control), `VoiceChat` session: capture chain -> transmitter -> link;
  per-speaker jitter buffer + decoder -> mixer feed (Team/All centred, Proximity 3D on the speaker's pose), ducking,
  settings (integer-only JSON `saveSettings`/`loadSettings`), `SpeakerInfo` with level/talking for UI.
- `engine/voice/VoiceNetLink.h`: `voiceLinkFor(NetClient&)`.
- `engine/voice/VoiceChatInput.h`: InputFlow context `VoiceChat` with `Voice.PushToTalk` (V, gamepad D-pad Down, consume=false),
  `Voice.ToggleMute` (F7), `Voice.CycleChannel` (F8); focus loss cancels PTT and sends one end-of-talk marker.
  Logged as InputFlow Stage 69 in `docs/enhanced-input-agent-handoff.md`.

## Tests (real, Linux x86_64 gcc Release)
`aiverse_voice_chat_tests` (CTest `voice_chat`): open mic headless, InputFlow PTT (25 packets, end marker on focus loss),
proximity left/right ratio 44.4 and silence at 200 m, team centred, settings round trip, through the real match server
(5% datagram loss, 20+-10 ms: 133 frames decoded, mute stops forwarding). `aiverse_tests` full: 279,743 checks, 0 failed after
the mixer change. Recorded together with V4 in `docs/evidence/voice-chat-v4-3bb530ef.json` (exit 0).
Not run: Mac quick gate, real microphone hardware, Windows, Android, iOS, web.

## Next
V4 — microphone permission per platform and the game.json `"voice"` key in aiversebuild.
