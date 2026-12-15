# VOCE speech

A face, a caption and a panel: pick one of seven lines (Russian and English, with VOCE markup, numbers and a question)
and one of nine voices (presets, plus `crowd` with per-character variation by seed), change the character seed and
speed, and press Speak. Formant voices are synthesized on the device by `engine/audio/speech`; the mouth
follows `sound.speaking` viseme weights and the caption follows `sound.caption` word by word. "Queue three lines"
shows the speaker queue. Ctrl+Alt+R turns on the screen reader, which reads the focused button aloud.

The default voice `neural` plays lines baked ahead with Piper neural voices (`speech/neural_ru`, `speech/neural_en`;
the engine lays lips, word times and the caption along each recording). Voices: Piper `ru_RU-denis-medium` (dataset
CC0) for Russian and `en_US-ljspeech-medium` (LJ Speech, public domain) for English, from
https://huggingface.co/rhasspy/piper-voices. To re-bake after changing a line: put the two `.onnx` + `.onnx.json`
files in `voices/` (not committed), `pip install piper-tts`, run `python3 tools/speech/bake_lines.py demos/voce-speech`
(lines: `audio/speech_lines.json`, providers: `audio/speech_providers.json`). The other voices are VOCE's formant
synthesizer running in the browser.

Files: `audio.json` (`speech` voices), `scripts/view/speech.lua`, `ui/hud/speech.rml`. Docs: `docs/speech.md`.
Browser audio starts after the first click.
