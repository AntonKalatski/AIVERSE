# speech-synthesis (VOCE) — Stage S3 handoff, 2026-12-12

Owner: audio. Branch `claude/project-thread-56mb4r`. Tested commit `473a65be060aab950cf0731a1187566b48c5f206`. S1 (#509) and S2 (#514) are in main.

## Done (S3: audio engine, audio.json, Lua)
- `engine/audio/Audio.h` / `AudioEngine.cpp`: `PlayParams::clip` plays generated audio through a bank sound (its bus, limits, 3D, ducking; no far pair). A bank with a `"speech"` section gets a built-in `speech` sound (voice bus, 8 at once, oldest stolen, priority 5, music ducked 40 %) unless it defines one; banks without the section are unchanged.
- `engine/audio/SpeechPlayer.{h,cpp}`: `load(bank)` reads `"speech": {sound, cache, voices}`, `parseSpeechVoice` (preset + keys, readable errors), `line()` with an LRU cache keyed by voice parameters + seed + text, `say()`, `state()` (time, word index, mouth weights), `update()`.
- `engine/view/game/ScriptSound.{h,cpp}`: `sound.say(text, {voice, seed, gain, pan, pitch, x, y, z})`, `sound.speaking(handle)`; `engine/audio/AudioScriptSound` owns a `SpeechPlayer`; `apps/client/GameClient.cpp` loads it after the bank.
- Docs: `docs/speech.md` (new guide), `docs/game-format.md` (`"speech"` section), `docs/scripting.md` (two Lua rows).

## Tests (real)
`python3 tools/agents/evidence.py --id speech-synthesis-s3-audio-tests -- $BUILD_ROOT/aiverse_speech_audio_tests`, Linux gcc: 29 passed, 0 failed (`docs/evidence/speech-synthesis-s3-audio-tests.json`): built-in sound, voice parsing errors, playback RMS, state time / word / visemes, forgetting finished lines, cache hits and LRU cap, default voice fallback, missing sound, 3D near 0.072 vs far 0.012 RMS, ordinary sounds unaffected, clip override. Built `aiverse_game_audio`, `aiverse_game_view`, and the client objects `GameClient.cpp.o` / `ClientScript.cpp.o` without errors. The Lua binding has no automated test yet (planned with the S4 talking-character test). Mac / Android / web: NOT RUN.

## Next
S4: talking characters: ECS request component (`SpeakRequest` presentation event from dialogue / LLM / scripts) → a presentation system that calls `SpeechPlayer::say` at the entity position, drives `vivid::Face::setViseme` from `SpeechState::visemes`, and feeds subtitles (word highlight) with the TouchAccessibility subtitle style; Lua test of `sound.say` / `sound.speaking`.
