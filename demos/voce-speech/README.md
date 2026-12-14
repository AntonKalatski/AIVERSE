# VOCE speech

A face, a caption and a panel: pick one of seven lines (Russian and English, with VOCE markup, numbers and a question)
and one of nine voices (presets, plus `crowd` with per-character variation by seed), change the character seed and
speed, and press Speak. Every line is synthesized on the device by `engine/audio/speech` (no recordings); the mouth
follows `sound.speaking` viseme weights and the caption follows `sound.caption` word by word. "Queue three lines"
shows the speaker queue. Ctrl+Alt+R turns on the screen reader, which reads the focused button aloud.

Files: `audio.json` (`speech` voices), `scripts/view/speech.lua`, `ui/hud/speech.rml`. Docs: `docs/speech.md`.
Browser audio starts after the first click.
