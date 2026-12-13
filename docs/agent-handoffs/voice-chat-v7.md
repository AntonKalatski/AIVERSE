# voice-chat — V7 handoff (client, MCP, Studio, skill, devlog)

Branch `claude/project-thread-lou7fx`, stage commits `07c551c2` (client) and `130c378d` (ops, Studio, skill, devlog);
evidence `docs/evidence/voice-chat-v7-130c378d.json` (exit 0).

## What changed
- `apps/client/ClientVoice.*`: session follows the online connection when game.json has "voice"; own InputFlow owner
  (context VoiceChat), text-field capture respected, mobile background pause, permission-gated microphone,
  `userDataDir()/voice.cfg`, game.json mode/channel defaults; `voice.*` opened in ClientScript. CMake option
  `AIVERSE_CLIENT_WITH_VOICE` (aiversebuild sets it from game.json; scene clients OFF) -> `AIVERSE_CLIENT_NO_VOICE` stubs.
- `Voice.CycleChannel` default moved F8 -> F9 (F8 is the client UI debugger).
- `engine/platform/Microphone.h`: `permissionName` inline (MicrophoneCommon.cpp removed: link order of client_runtime).
- `apps/editor/core/VoiceOps.*`: `voice_get`, `voice_set`, `voice_simulate`; Studio group `voice_chat`
  (StudioTools.h) and web tool panel "Voice Chat" (on demand, Gameplay); test `tests/voice/voice_mcp.py` (CTest voice_mcp).
- Skill `skills/network/aiverse-voice-chat` (catalog regenerated). Devlog entry 2026-12-13-voice-chat with frame from
  `tests/voice/voice_capture.py`; roadmap network/voice-chat done (2026-12-13); feed regenerated.

## Tests (real, Linux x86_64)
voice_core, voice_net, voice_chat, voice_mcp pass; aiverse_client (AiverseGame) builds and links; Studio web tsc clean,
test:dock 80/0, test:shell 81/0 (on-demand panel list updated in tests/nested-dock.mjs).
Not run: Mac quick gate, Windows/Android/iOS/web builds, a real two-player session with microphones, native Studio build,
a real Studio screenshot of the panel (the devlog frame is rendered from voice_simulate output instead).

## Open
Online backend should issue voice tickets for parties when it lands; web capture path unverified.
