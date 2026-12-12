# speech-synthesis (VOCE) — Stage S1 handoff, 2026-12-12

Owner: audio. Branch `claude/project-thread-56mb4r`. Tested commit `767b13eddec6be9a4be194b7236840a43064196a`.
Roadmap: system `audio`, items `speech-synthesis` (in-progress) and `screen-reader` (planned), target 4.2.0 (landed in main via #502).

## Done (S1: CPU core)
- `engine/audio/speech/Speech.h` — public API: phoneme inventory `Ph`, `Viseme` (order of `vivid::Viseme` and libraries `LipViseme`), `Voice` + presets (male, female, child, elder, robot, giant, whisper) + `varied(voice, characterSeed)`, `transcribe`, `numberToWords`, `plan`, `controls`, `renderSample` / `render`, `visemeKeys` / `sampleVisemes`, `synthesize`, `toPcm16`.
- `engine/audio/speech/SpeechText.cpp` — UTF-8 tokens, per-word language by script, digits as words (RU with thousand/million agreement, EN), markup `+` stress, `*emphasis*`, `[pause ms]`, `[rate x]`, `[pitch x]`. Russian rules: stress dictionary (~120 words) and penultimate fallback, clitics unstressed, vowel reduction, iotated vowels, palatalisation, ж/ш/ц hard, щ long, ться/тся, г→в in -ого/-его, silent consonants (здравствуй, солнце, сердце), final devoicing and regressive voicing. English: lexicon (~110 words), digraphs, magic e, vowel teams, r-coloured vowels, -tion/-sion/-ture/-ed/-le, stress heuristics, schwa reduction. Prosody: durations by class and stress, phrase declination, accents, yes/no question rise, continuation rise, final fall, phrase-final lengthening, pauses on punctuation.
- `engine/audio/speech/SpeechRender.cpp` — acoustic table, frame control track (2.9 ms at 22.05 kHz): F0 linear per frame with exact phase integral, harmonic amplitudes = glottal tilt × 5-resonator envelope × higher-pole correction, normalised to the voicing level; noise = band-pass FIR kernels (frication, bursts, aspiration, breath through formants), pitch-synchronous modulation for voiced fricatives. `renderSample(track, i)` depends only on the track and `i` (input of the S2 GPU twin).
- `aiverse_speech` static library (no dependencies), linked into `aiverse_audio`; test `aiverse_speech_tests` (`ctest -R speech`).

## Tests (real)
`python3 tools/agents/evidence.py --id speech-synthesis-s1-tests -- $BUILD_ROOT/aiverse_speech_tests` on Linux x86-64 gcc Release: 58 passed, 0 failed (`docs/evidence/speech-synthesis-s1-tests.json`). Covers RU/EN transcription, numbers, timing contiguity, rate/pause markup, question intonation, voice validation and variation, determinism by seed, level, formant bands (и F2 vs а/у, а F1), fricative spectra (с vs ш, з voicing), preset pitch (115 / 210 Hz), slice render == whole render, visemes (Mbp on м, sum 1). clang `-Wall -Wextra -Werror` syntax check clean. Mac, Android, web: NOT RUN.
Listening samples (9 WAV, RU/EN, all presets, a UI menu line) and a spectrogram were written with `aiverse_speech_tests --wav <dir>` to the project files folder `speech-synthesis/s1/`.

## Limits
Formant synthesis sounds synthetic; English rules cover common patterns only (lexicon grows with the Studio stress editor in S7). No audio/ECS/UI integration yet.

## Next
S2: GPU twin `audio.speech_render` (one shader body for Vulkan/GLES/Metal) over the control-track buffers, tolerance check vs `renderSample` on lavapipe, compute twin catalog entry. Then S3 (`AudioEngine::playClip`, `audio.json` voices, cache, Lua `speech.say`).
