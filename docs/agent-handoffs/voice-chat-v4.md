# voice-chat — V4 handoff (microphone permission, game.json "voice")

Branch `claude/project-thread-lou7fx`, stage commit `3bb530ef` (full SHA in `docs/evidence/voice-chat-v4-3bb530ef.json`).

## What changed
- `engine/platform/Microphone.h` (`aiverse::platform::microphone`): `Permission {Unknown, Asking, Granted, Denied}`,
  `permission()`, `request()`, `permissionName()`. Back ends in `engine/platform/microphone/`: Apple (AVCaptureDevice
  authorization, links AVFoundation), Android (JNI `microphonePermission()I` / `requestMicrophone()V` on `AiverseActivity`,
  result through `onRequestPermissionsResult`, request code 7301), None (desktop: Granted; web: Unknown, the browser asks on
  getUserMedia). Built into `aiverse_runtime`.
- `tools/aiversebuild/Plugins.*`: game.json `"voice": true` or `{"enabled": true, "microphoneReason": "..."}` adds
  `NSMicrophoneUsageDescription` (iOS/macOS, default text "Talk to other players with voice chat.") and Android
  `RECORD_AUDIO` + `MODIFY_AUDIO_SETTINGS`. Without the key nothing is added (no microphone prompt in games without voice).
- `engine/audio/AudioCapture.cpp`: Android capture uses the voice-communication preset (AAudio and OpenSL), which turns on the
  platform echo canceller/NS/AGC.
- `docs/game-format.md`: the `"voice"` key.

## Tests (real, Linux x86_64 gcc Release)
Evidence `docs/evidence/voice-chat-v4-3bb530ef.json` (exit 0): `aiverse_voice_tests`, `aiverse_voice_net_tests`,
`aiverse_voice_chat_tests` (incl. permission test), `aiverse_tests aiversebuild` 52 checks, 0 failed (incl.
`aiversebuild_voice_microphone_permission`). The runtime objects MicrophoneCommon/MicrophoneNone compiled in `aiverse_runtime`;
the full runtime does not link in this container (no GLES/EGL headers, environment). MicrophoneAndroid.cpp passed a syntax check
against host JNI headers only.
Not run: Mac quick gate, Apple build of MicrophoneApple.mm, Android/iOS device prompt, web.

## Next
V5 — GPU twin `voice.denoise` (per-bin minimum statistics + Wiener gain, Tolerance), catalog entry, CPU budget per speaker.
