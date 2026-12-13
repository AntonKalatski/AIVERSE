# voice-chat — V1 handoff (core: codec, DSP, jitter buffer)

Branch `claude/project-thread-lou7fx`, stage commit `afc692fa39cf37ba99df90b7a9f40fa2d3453b8e`.

## What landed on the branch
- `third_party/opus` — libopus v1.5.2 (BSD-3), float C sources only (see its README); `third_party/notices.json` entry.
- `engine/voice/` (target `aiverse_voice`, alias `AIVERSE::voice`, links only `aiverse_opus`):
  - `VoiceFormat.h/.cpp` — 12-byte header + Opus payload, `peekVoicePacket` for the relay, wrapping `seqDelta`.
  - `VoiceDsp.h/.cpp` — `HighPass`, `NoiseSuppressor` (1024 FFT, hop 512, sqrt-Hann, minimum statistics, decision-directed
    Wiener gain, latency 1024 samples), pure `denoiseBinUpdate` (reference for the V5 GPU twin), `VoiceActivity`, `AutoGain`,
    `CaptureChain`.
  - `VoiceCodec.h/.cpp` — `VoiceEncoder`/`VoiceDecoder` (VOIP, FEC, DTX, concealment). `GPU-TWIN: exempt` marker;
    catalog row `voice.opus_codec` (Exempt) in `engine/compute/ComputeTwinCatalog.h`.
  - `JitterBuffer.h/.cpp` — adaptive target from RFC 3550 jitter, FEC from the next packet, concealment, end-of-talk,
    overflow drop.
  - `VoiceTransmitter.h/.cpp` — OpenMic / PushToTalk / Muted gate, end-of-talk marker.
- `tests/voice/voice_core_test.cpp`, CTest `voice_core`.

## Tests (real)
`python3 tools/agents/evidence.py --id voice-chat-v1-afc692fa -- sh -c 'cmake --build "$BUILD_ROOT" --target aiverse_voice_tests && "$BUILD_ROOT/aiverse_voice_tests"'`
on Linux x86_64 (gcc, Release): exit 0. Report `docs/evidence/voice-chat-v1-afc692fa.json`.
Measured: noise attenuation 18.9 dB with speech level change 0.0 dB; SNR 14.2 -> 23.4 dB; VAD 98 % hit, 0 % false alarms;
Opus 9.5 kbit/s average with DTX, envelope correlation 0.999; jitter buffer envelope correlation 0.967 / 0.954 / 0.956 at
0 / 10 / 20 % loss with 80 ms jitter, one talk spurt, no late packets.
Also: `python3 tools/compute/check_twin_catalog.py` OK (84 algorithms); CTest compute_profile/compute_twin pass;
`python3 tests/notices/notices_test.py` OK. Not run: Mac, Windows, Android, iOS, web (no voice integration yet).

## Next
V2 — unreliable datagram kind (`Conn::sendDatagram`) in UDP / secure UDP / loopback / SimNet, `VoiceRelay` server extension
(channels, mute/block, rate limit), SimNet routing tests.
