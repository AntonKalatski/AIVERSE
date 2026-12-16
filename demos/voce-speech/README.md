# VOCE speech

A face, a caption and a panel: pick one of seven lines (Russian and English, with VOCE markup, numbers and a question)
and one of eleven voices (two neural, presets, plus `crowd` with per-character variation by seed), change the character seed and
speed, and press Speak. Formant voices are synthesized on the device by `engine/audio/speech`; the mouth
follows `sound.speaking` viseme weights and the caption follows `sound.caption` word by word. "Queue three lines"
shows the speaker queue. Ctrl+Alt+R turns on the screen reader, which reads the focused button aloud.

The default voices `neural` (female) and `neural_male` play lines baked ahead with Kokoro neural voices through
VOCE's own on-device path (`speech/neural_ru`, `speech/neural_en`, `speech/neural_ru_m`, `speech/neural_en_m`; the
engine lays lips, word times and the caption along each recording). Voices: Russian `sveta` and `dima` from the
Kokoro fine-tune zaakirio/kokoro-ru (weights OpenRAIL per its model card; voices recorded by consenting studio
actors), English `af_heart` and `am_michael` from Kokoro-82M (Apache-2.0, onnx-community/Kokoro-82M-v1.0-ONNX). To
re-bake after changing a line: put the models in `voices/` (not committed): `kokoro-en.onnx` (fp32 `onnx/model.onnx`)
with its `config.json` as `kokoro-en.onnx.json`; `kokoro-ru.onnx` and `kokoro-ru-dima.onnx` made by
`tools/speech/kokoro_graph.py` from the kokoro-ru models, each with the same config as `.onnx.json`; the style packs
`sveta.bin`, `dima.bin`, `af_heart.bin`, `am_michael.bin`. Then build `aiverse_speech_say`, put it on `PATH` and run
`python3 tools/speech/bake_lines.py demos/voce-speech --force` (lines: `audio/speech_lines.json`, providers:
`audio/speech_providers.json`). The other voices are VOCE's formant synthesizer running in the browser.

Files: `audio.json` (`speech` voices), `scripts/view/speech.lua`, `ui/hud/speech.rml`. Docs: `docs/speech.md`.
Browser audio starts after the first click.
