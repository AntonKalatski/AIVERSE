---
name: aiverse-speech
description: Make AIVERSE characters talk and read the UI aloud with VOCE speech synthesis - audio.json "speech" voices, Lua sound.say with speakers, captions and lip sync (VIVID visemes), baked external voices (Piper or a cloud TTS) via speech_bake, neural Piper and Kokoro voices on the device, the screen reader for blind players, speech_* MCP ops and the Studio Speech panel.
---

# Speech (VOCE)

Read `docs/speech.md` first. Code: `engine/audio/speech/` (text → phonemes → prosody → closed-form render, GPU twin
`audio.speech_render`), `engine/audio/SpeechPlayer.*` (voices, line cache, speaker queues, captions, baked lines),
`engine/ui/UiScreenReader.*` + `engine/platform/SystemSpeech.h` (screen reader, system voices).
Speech is presentation only: it never enters a tick, command, replay, save or checksum. Do not add a second synthesizer,
lip-sync table or caption system: reuse `SpeechPlayer`, `speech::visemeKeys`, `Face::setVisemeWeights`.

## Give a character a voice (data only)

1. `speech_voices`: presets (male, female, child, elder, robot, giant, whisper), the game's voices with resolved settings
   and loader warnings.
2. Try lines with `speech_preview` `{text, voice}` or an inline `define` (`{"preset": "female", "pitch": 210,
   "lang": "ru"}`). Markup: `+` before a stressed vowel (`зам+ок`), `*emphasis*`, `[pause 300]`. Read `words`
   (times + phonemes) to fix stress; `wav_base64` to listen.
3. Save with `speech_voice_set` `{name, voice}` (`voice: null` deletes). The engine's loader checks it before writing.
4. Lua (UI or game scripts, client side): `sound.say(text, {voice = "guard", speaker = id, label = "Guard",
   priority = 1, interrupt = false})`, `sound.speaking(id)`, `sound.silence(id)`, `sound.captions()` for subtitles.
   VIVID faces take visemes from the speaker automatically; other rigs read `sound.caption` / speaker state.

## Lead characters: baked external voices

1. `speech_voice_set` with `"baked": "speech/<voice>"` (keep `preset` / `pitch` as the fallback for missing lines).
2. Provider in `audio/speech_providers.json`: `{"voices": {"<voice>": {"command": [..., "{out}"], "stdin": "{text}"}}}`
   (Piper: `["python3", "-m", "piper", "-m", "voices/<model>.onnx", "-f", "{out}"]`; VOCE's own neural path:
   `["aiverse_speech_say", "--model", "voices/kokoro-ru.onnx", "--style", "voices/sveta.bin", "--lang", "ru", "--out", "{out}"]`
   with `"stdin": "{markup}"` (keeps `+` stress); check the voice's licence; a cloud TTS script reads its API key from
   the environment, never from the game).
3. Lines come from `audio/speech_lines.json` and literal `sound.say("...", {voice = "x"})` calls. `speech_lines` shows
   each line's status; `speech_bake` makes missing files (`force` redoes them). Lips and captions follow the recording's
   pauses (`audio::alignToClip`). Lines without a file are synthesized with one warning.
4. Never run providers from the game build.

## Neural voices on the device (Piper / VITS or Kokoro through SYNAPSE)

1. Copy `<model>.onnx` and `<model>.onnx.json` (a Piper voice whose licence allows shipping) into the game, then
   `speech_voice_set` `{"neural": "voices/<model>.onnx", "lang": "ru"}` (`speaker` for multi-speaker models).
   Kokoro (more natural, heavier: 326 MB, about real time on 4 desktop cores): fp32 `model.onnx` of
   onnx-community/Kokoro-82M-v1.0-ONNX, its `config.json` saved as `<model>.onnx.json`, plus `"style": "voices/<name>.bin"`.
   Russian fine-tunes exported with Loop / If: `tools/speech/kokoro_graph.py` copies their weights into the English
   graph first (docs/speech.md). Prefer baked lines for Kokoro on phones and the web.
2. `speech_preview` returns `source: "neural"` and `ipa` (the symbols sent to the model); `source: "synth"` with a
   warning means the model could not be read or ran. Lips and captions follow the model's own phoneme durations.
3. Lines render on a background thread (~0.5x real time + ~1 s per new line length on a desktop CPU): a speaker's
   line starts when ready, queued lines render while the current one plays, `sound.prepare(text, {voice, speaker})`
   renders dialogue ahead. `say` of an unrendered line returns nil and plays later. On the web and phones prefer baked
   lines (web renders on the main thread; phone speed is not measured).

## Screen reader (accessibility)

On by `game.json` `"accessibility": {"screenReader": true}`, the main menu section «Доступность» / Accessibility, the
pause menu row, `AIVERSE_SCREEN_READER=1` or Ctrl+Alt+R (InputFlow context `Accessibility.ScreenReader`). It reads focus,
hover, `aria-live` regions and `aria-describedby` in RmlUi documents; Lua `game.announce(text)`. Give every control a
readable label (`aria-label` for icons). It prefers the system voice (VoiceOver, TalkBack, SAPI, Web Speech,
speech-dispatcher) and falls back to VOCE.

## Studio

Panel **Speech** (Gameplay group, opens on demand): voices with sliders, preview with word timing, save, lines of baked
voices with Bake. It runs the same ops.

## Check

`ctest -R "speech|screen_reader_input|system_speech"`, `aiverse_ui_viewport_tests`, `speech_mcp`. Listen to previews;
never claim a voice sounds right without hearing it.
