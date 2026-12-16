# speech-synthesis (VOCE) — Stage S6b handoff (neural voices on the device), 2026-12-14

Owner: audio. Branch `claude/project-thread-56mb4r`. Stage commit `1d4f1b23b9f048f2e4f34fc34145efd9cda9b960`.

## Done
- `engine/audio/speech/SpeechIpa.cpp` (`speech::ipaTokens`, `ipaString`, declared in Speech.h): planned phones to espeak-style IPA, one code point per token with its phone index. Russian: stressed а -> ɑ (a after й), ё -> ɵ, unstressed а / о -> ʌ (a word-final, ə in an unstressed monosyllable), final unstressed и -> ɪ, ы -> y, hard л -> ɭ, ч -> tʃʲ, щ -> ɕ; English diphthongs from VOCE vowel pairs (O U -> oʊ, E I -> eɪ), ɹ, ɚ. Text punctuation after words, dash -> comma, ellipsis -> full stop.
- `engine/audio/speech/NeuralVoice.{h,cpp}` (lib `aiverse_speech_neural`): Piper config parser, `piperIds` (^ _ (id _)* $ with owners), `retimePlan`, `NeuralVoice` on a SYNAPSE session planned for `maxIds` (256, input padded, `input_lengths` masks; longer lines split at sentence / comma / space). The graph's only Ceil output (w_ceil, what piper_tts.patch_voice_with_alignment exposes) is added as a model output in memory, so phones / words / visemes follow the model's durations exactly. Output peak = voice.volume, length_scale / rate.
- `engine/audio/NeuralSpeechBackend.{h,cpp}`: `makeNeuralSpeechBackend(reader)`: one render thread (render-only lock, models cached by path, failed loads remembered), WorkerPool with half the hardware threads; no-thread web renders inside submit().
- SpeechPlayer: voice keys `neural`, `speaker`; `setNeural`, `usesNeural`, `prepare`, `rendering`; speaker lines wait for audio (`Speaker::rendering`, counted in `queued`), the next queued line renders while the current plays, anonymous `say` returns kNoVoice and plays from update(); failures and a missing backend fall back to formant synthesis with one warning per voice. `line()` renders synchronously (Studio).
- Client: CMake option `AIVERSE_NEURAL_VOICES` (ON) links `aiverse_speech_neural` into game client targets; GameClient starts the backend only when a voice names `neural`, prints speech warnings that arrive later. Lua `sound.prepare(text, {voice, seed, speaker})`.
- Editor: `speech_preview` renders neural voices (backend kept per project), returns `source: "neural"` and `ipa`; voice JSON lists neural / speaker. Studio Speech panel: model field, (neural) label, IPA line.
- Fix: `enRules` `starts` called std::string::compare past the end (threw for "auto", "data"; the screen reader crashed the demo reading such UI words). Regression check in speech_test.
- Docs: docs/speech.md "Neural voices on the device", docs/scripting.md sound.prepare, skill aiverse-speech, devlog entry 2026-12-14-voce-neural-voice, roadmap speech-synthesis text.

## Tests (real, Linux, Release build tree `$BUILD_ROOT`)
- `aiverse_speech_neural_tests`: 67 checks without a model; with `AIVERSE_PIPER_MODEL=voices/ru-irinia-medium.onnx` 74 (real voice: 22050 Hz, peak = volume, 6 words increasing, sentence pause > 0.2 s, async = sync). Evidence docs/evidence/speech-synthesis-s6b-neural.json.
- `speech_mcp.py` with the same model: preview source neural, ipa "zdrˈɑstvuj, pˈutnʲik.". Evidence docs/evidence/speech-synthesis-s6b-mcp.json.
- ctest speech, speech_audio, speech_lua, system_speech, screen_reader_input, aiverse_ui_viewport_tests, ecs_only_engine, msvc_string_limits: pass. tsc of apps/studio-web clean. em++ / clang++ / MinGW -Wall -Wextra -Werror -fsyntax-only on the new and changed engine files clean.
- AiverseGame (Vulkan lavapipe, Xvfb, AIVERSE_AUDIO=null) with a scratch copy of demos/voce-speech plus voice `irina` = ru-irinia-medium: frame 242 shows word 3 «Дорога» lit and the mouth rounded (oh 0.80 at 2.07 s, matching the model's timing); `AIVERSE_AUDIO_CAPTURE` mix has both lines (gap between them from software rendering sharing the 4 cores). Frames and audio in project files speech-synthesis/s6b.
- Speed (cloud container, 4 lanes): 4.1 s line in 2.7 s including planning; a cached plan about 2 s per 3.8 s; planning roughly doubles a run (SYNAPSE plans per output length, maxPlans 1 because each plan copies the 63 MB weights).
- NOT RUN: web build of a game with a neural voice, Android / iOS, Mac, Windows, GPU backend for the model.

## Next
- Phone timing (via the coordinator), web demo with a neural voice (needs threads build or baking), SYNAPSE weight sharing between plans would allow maxPlans > 1.
