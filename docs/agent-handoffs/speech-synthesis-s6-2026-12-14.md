# speech-synthesis (VOCE) — Stage S6 handoff (baked external voices), 2026-12-14

Owner: audio. Branch `claude/project-thread-56mb4r` (main frozen until the v4.1.0 tag: land after the freeze). Tested commit `ae12a38b9aba75c5d79efacc62ded8190f5e0bb6`.

## Done
- `engine/audio/SpeechPlayer.{h,cpp}`: voice key `"baked": "<folder>"`. `SpeechPlayer::line` plays `<folder>/<bakedLineKey(text)>.wav` when the reader (`setReader`, GameClient passes `platform::readContentFile`) finds it; the line goes through the same LRU cache. `bakedLineKey` = FNV-1a 64 hex of the whitespace-normalized text. `alignToClip` maps the engine plan (phones, words, viseme keys) piecewise onto the recording: voiced span onto voiced span, planned pauses (silent phones >= 40 ms) onto the longest quiet runs (>= 80 ms, 3 % of peak). Missing file = formant synthesis + one warning per voice.
- `tools/speech/bake_lines.py`: bakes lines from `audio/speech_lines.json` and Lua `sound.say("...", {voice = "x"})` literals through providers in `audio/speech_providers.json` (argv, no shell, cwd = game, `{text}` / `{out}`), writes `index.json`.
- `docs/speech.md` "External and neural voices" (Piper example).

## Tests (real)
- `aiverse_speech_audio_tests` 58/58 (new: key matches the Python key, baked line read once and cached, rms, words inside the clip, a 0.4 s longer comma pause moves the second word by 0.4 s +- 0.05, missing-file fallback with one warning, playback renders sound). Evidence `docs/evidence/speech-synthesis-s6-audio-tests.json`.
- `apps/client/GameClient.cpp` object compiles.
- Manual end-to-end (not committed: the Piper voice model is licensed separately): `bake_lines.py` with Piper `ru-irinia-medium` (rhasspy/piper GitHub release) baked 2 lines in 2.7 s on CPU; a scratch program with `SpeechPlayer` + file reader got bakedHits 2, 0 warnings, word times following the recording's pauses (frame in project files, speech-synthesis/s6).
- SYNAPSE check of the same model: loads, session create refuses RandomNormalLike, ScatterND, NonZero, GatherND, CumSum, GatherElements, and VITS needs a data-dependent output length. The SYNAPSE thread plans these as its stage N8 (bounded symbolic dims + validLength); on-device neural voices wait for it.
- NOT RUN: Mac / Windows / web / Android for this stage (pure C++ + Python, no platform code).

## Next
- On-device neural voice provider over SYNAPSE when N8 lands; S7 Studio panel / MCP speech ops / skill; S8 web demo, devlog, site; land after the v4.1.0 freeze.
