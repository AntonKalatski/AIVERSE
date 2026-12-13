# speech-synthesis (VOCE) — Stage S4 handoff, 2026-12-12

Owner: audio (lips: VIVID Face API addition). Branch `claude/project-thread-56mb4r`. Tested commit `94eca68dd31e945919720af62035ddf1aa0e4046`. S1 (#509), S2 (#514) and S3 (#520) are in main.

## Done (S4: talking characters)
- `engine/audio/SpeechPlayer.{h,cpp}`: speakers. `speak(SpeakOrder{speaker, voice, text, label, params, seed, priority, interrupt})` plays one line at a time per speaker id and queues the rest (higher priority first; `interrupt` cuts the current line and drops the queue; speaker 0 plays at once). `speakerVoice`, `queued`, `moveSpeaker` (current and queued lines follow a walking character), `silence`, `captions()` (playing speaker lines, oldest first, with label, word index and its byte range). `update()` starts the next queued lines; `apps/client/GameClient.cpp` calls it every frame.
- Lua (`engine/view/game/ScriptSound.{h,cpp}`, `engine/audio/AudioScriptSound.{h,cpp}`): `sound.say` takes `speaker`, `label`, `priority`, `interrupt`; new `sound.speaker(id)` → handle, queued; `sound.silence(id [, fade])`; `sound.captions()`; `sound.caption(handle)` → before, word, after.
- `engine/character/vivid/Face.{h,cpp}`: `Face::setVisemeWeights(weights[6], intensity)` blends the six mouth recipes (smooth coarticulation; `setViseme` unchanged, shares the recipe table).
- `apps/renderbench/VividHumans.h`: recipe key `"speech": {text, voice, seed, start, period, wav}` makes a bust talk in captures (mouth from `speech::sampleVisemes`, optional WAV of the same line). Renderbench links `aiverse_speech` in its VIVID block.
- Dialogue / narrative / LLM: no bridge code in the engine (engine/ must not include libraries/). Documented pattern in `docs/speech.md` "Talking characters": the dialogue owner hands its text to `speak` / `sound.say{speaker=...}`.
- Docs: `docs/speech.md` (Talking characters section, tests), `docs/scripting.md` (four rows).

## Tests (real)
- `python3 tools/agents/evidence.py --id speech-synthesis-s4-audio-tests -- $BUILD_ROOT/aiverse_speech_audio_tests`, Linux gcc: 43 passed, 0 failed (`docs/evidence/speech-synthesis-s4-audio-tests.json`); new checks: queue behind a playing line, priority order, two speakers at once, captions order / label / word byte range, next queued line starts after `update()`, interrupt, moveSpeaker, silence, anonymous lines, empty text, captions empty at the end.
- `python3 tools/agents/evidence.py --id speech-synthesis-s4-lua-tests -- $BUILD_ROOT/aiverse_speech_lua_tests`: 7 passed, 0 failed (`docs/evidence/speech-synthesis-s4-lua-tests.json`): say / speaking / caption, unknown handles, speaker queue, sound.speaker, captions, silence.
- `ctest -R "speech|vivid_face$"`: speech, speech_audio, speech_lua, vivid_face passed (vivid_face adds blend checks: weights sum, silence = neutral, NaN rejected, intensity scale).
- Built `aiverse_game_audio`, `aiverse_game_view`, `aiverse_client` object `GameClient.cpp.o` without errors. `VividHumans.h` compiled in renderbench (see below).
- Mac / Android / web: NOT RUN.

## Next
- S5 screen reader: RmlUi focus / InputFlow navigation actions → narration through `SpeechPlayer` (voice bus, interrupts), platform TTS where present, accessibility settings.
- Devlog entry with a talking-bust frame, then S6 (external / SYNAPSE voices), S7 (Studio, MCP, skill), S8 (web demo).
