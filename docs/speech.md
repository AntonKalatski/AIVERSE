# Speech synthesis (VOCE)

VOCE gives any character a voice from text inside the engine: no network, no recorded lines. Lips of VIVID faces
follow the phonemes, subtitles know when each word is spoken, and the same voices will read menus to blind players
(screen reader, release 4.2.0). Presentation only: the simulation never waits for or reads speech.

Status: stages S1 (synthesizer), S2 (GPU twin), S3 (audio engine, `audio.json`, Lua) and S4 (talking characters:
speaker queues, subtitles, VIVID lips), S5 (screen reader for the UI, system voices), S6 (baked external voices),
S7 (Studio / MCP) and S8 (demo) are in `main`. S6b adds neural voices rendered on the device (below).

## Quick start

`audio.json`:

```json
{
  "speech": {
    "voices": {
      "narrator": {"preset": "female", "rate": 0.95},
      "guard":    {"preset": "male", "pitch": 98, "vary": true},
      "drone":    {"preset": "robot"}
    }
  }
}
```

Lua (view scripts and the UI Lua):

```lua
local line = sound.say("Стой! Кто идёт?", {voice = "guard", seed = unit_id, x = 12, z = 30})
-- every frame
local playing, t, word, text, mouth = sound.speaking(line)
```

C++:

```cpp
audio::SpeechPlayer speech(engine);       // engine/audio/SpeechPlayer.h
speech.load(bank);                        // after AudioEngine::loadBank
auto v = speech.say("guard", "Hello traveler!", params, characterSeed);
auto s = speech.state(v);                 // s.visemes -> vivid::Face::setViseme, s.word -> subtitles
```

## Talking characters

A speaker is any stable id (entity, NPC id). It says one line at a time; further lines wait in its queue, a higher
`priority` goes first, `interrupt` cuts the current line and drops the queue. Several speakers talk at once.

```lua
-- a dialogue line, a bark, or an LLM reply: the same call
sound.say(reply, {voice = "guard", speaker = npc_id, label = "Страж", seed = npc_id, x = p.x, y = p.y, z = p.z})
-- every frame: lips and subtitles
local line = sound.speaker(npc_id)
if line then local _, _, _, _, mouth = sound.speaking(line) --[[ mouth weights -> face ]] end
for _, c in ipairs(sound.captions()) do draw_subtitle(c.label, c.before, c.word, c.after) end
```

C++: `audio::SpeechPlayer::speak(SpeakOrder)`, `speakerVoice`, `queued`, `moveSpeaker` (follows a walking
character), `silence`, `captions()`; `update()` once per frame starts the next queued lines (the game client does
it). Dialogue systems (BehaviorDialogue lines, narrative cues with a speaker and text, LLM replies) stay in their
own code and hand their text to `speak`; VOCE never reads game state.

Lips: `speech.state(voice).visemes` are six weights in `vivid::Viseme` order;
`vivid::Face::setVisemeWeights(weights, intensity)` blends the mouth shapes of all six (smooth coarticulation
instead of snapping to the strongest one). Renderbench VIVID recipes take `"speech": {"text", "voice", "seed",
"start", "period", "wav"}` to make a bust talk in captures (`apps/renderbench/VividHumans.h`).

## Screen reader

The game client reads its RmlUi documents aloud for blind and low-vision players (`engine/ui/UiScreenReader.h`,
owned by `ui::UiLayer::screenReader()`). Off by default. Turn it on with **Ctrl+Alt+R** on any screen (InputFlow
action `Accessibility.ToggleReader`; **Ctrl+Alt+Space** = `Accessibility.ReadAgain`, **Ctrl+Alt+A** =
`Accessibility.ReadScreen` reads all text on the screen), from UI Lua with
`game.screenReader(true)`, as a game default with `game.json` `"accessibility": {"screenReader": true}`, or for a test
run with `AIVERSE_SCREEN_READER=1`. The player's choice is saved in `accessibility.cfg` in the user data folder.

What it reads: the focused element when Tab, a gamepad or a script moves focus, the element under the pointer
(`screenReaderHover`), and `aria-live` regions when their text changes (`assertive` cuts in). Each element is read as
name, role, value and state: «Громкость музыки, ползунок, 40», "Subtitles, checkbox, checked, unavailable". Typing in
a field is not echoed; a password is never read. Role words are Russian or English after the UI language.

Make a document readable:

| Markup | Effect |
|---|---|
| `aria-label="Settings"` | name of an icon-only control |
| `aria-labelledby="id"` | name from another element's text (slider captions) |
| `alt`, `title`, `placeholder` | names for images, tooltips, empty fields |
| `role="button"`, `aria-checked`, `aria-valuenow`, `aria-valuetext`, `aria-disabled` | for custom widgets made of divs |
| `aria-hidden="true"` | decoration skipped with its children |
| `aria-live="polite"` / `"assertive"` | toasts, timers, alerts read when they change |

`<button>`, `<a>`, `<input>` (checkbox, radio, range, text), `<select>`, `<textarea>`, `<img>`, `<h1>`..`<h6>` and
elements with `onclick` / `data-event-click` get their roles without markup; `aria-describedby="id"` adds a description
read last («Вкл, кнопка, Экранный диктор»).

Voice: the player's system voice when the platform has one (`engine/platform/SystemSpeech.h`: AVSpeechSynthesizer on
macOS / iOS, SAPI 5 on Windows, Web Speech in browsers, speech-dispatcher `spd-say` on Linux, TextToSpeech on Android),
so the rate and voice they set in the OS apply; otherwise (no system voice, or `"screenReaderVoice": "engine"`) the VOCE voice `narrator` from
`audio.json` `"speech"` (default voice otherwise) as one speaker, so a new focus cuts the previous line. When VoiceOver
or Narrator is running and the player never chose, the reader starts on. The engine pause menu has a «Экранный
диктор: выкл / вкл» row (`screenReader` in the data model); the main menu has an «Доступность» section with the same
switch, the voice (system / game: `screenReaderVoice`) and reading under the pointer (`screenReaderHover`). On Android
the system voice is `android.speech.tts` through `AiverseActivity.ttsSpeak` (`SystemSpeech.java` in the Android
template) and TalkBack turns the reader on by default.

## Text

- Russian and English, chosen per word by script, so mixed lines work.
- Stress: `+` before a vowel (`молок+о`); `ё` is always stressed; a dictionary of common words; otherwise the
  penultimate syllable (Russian) or the first one after unstressed prefixes (English).
- Digits are read as words (`12` → «двенадцать», "twelve").
- Markup: `*word*` emphasis, `[pause 300]` milliseconds of silence, `[rate 1.2]` and `[pitch 0.9]` from that point on.
- Intonation: falling statements, rising yes/no questions, continuation rise on commas, wider range on `!`.

## Voices

Presets: `male`, `female`, `child`, `elder`, `robot`, `giant`, `whisper`. Keys: `pitch` (Hz), `pitchRange`,
`formantScale` (vocal tract size), `rate`, `breathiness`, `roughness`, `tilt` (brightness), `volume`, `whisper`,
`robot`, `seed`, `vary` (pitch ±8 %, formants ±4 %, rate ±6 % per character seed), `sound` (bank sound to play
through), `lang` (`ru`, `en`, `auto`), `baked` (folder of pre-rendered lines, see below).

The `"speech"` section also takes `"sound"` (default: the built-in `speech` sound on the voice bus, 8 at once,
music ducked by 40 %) and `"cache"` (synthesized lines kept for replays, default 64).

## Studio and agents

Studio panel **Speech** (Gameplay group, opens on demand) and MCP ops run the same code: `speech_voices` (voices with
resolved settings, presets), `speech_preview` (a line in a saved or inline voice: WAV, words with times and phonemes,
mouth keys; `source` says `baked` or `synth`), `speech_voice_set` (add / replace / delete, checked by the engine's loader,
undoable), `speech_lines` and `speech_bake` (baked voices; they run `tools/speech/bake_lines.py --json`, so Python 3 is
needed, `AIVERSE_PYTHON` overrides it). Skill: `skills/ui/aiverse-speech/SKILL.md`.

## How it works

`engine/audio/speech/Speech.h`: text → phonemes (`transcribe`) → durations and pitch (`plan`) → a control track of
2.9 ms frames (`controls`: F0 with an exact phase integral, harmonic amplitudes from a five-formant envelope, band-pass
noise kernels for fricatives, bursts and breath) → samples (`renderSample`). Each sample depends only on the track and
its index, so the GPU twin `engine/audio/speech/GpuSpeechRender.h` (catalog `audio.speech_render`, Tolerance 2e-3 /
70 dB; lavapipe 5.3e-6 / 129 dB) renders them in parallel. `visemeKeys` gives mouth keys in `vivid::Viseme` order at
every phoneme; `Utterance::words` gives word times and byte ranges in the source text.

Formant synthesis is clear but sounds synthetic. For lead characters bake the lines with an external voice (below).

## External and neural voices

A voice with `"baked": "speech/irina"` plays recorded or generated files instead of formant synthesis:

```json
{"speech": {"voices": {"irina": {"baked": "speech/irina", "lang": "ru", "preset": "female"}}}}
```

The engine looks for `<baked>/<key>.wav` (any format the audio engine loads), where `key` is 16 hex digits of
FNV-1a 64 over the line with surrounding whitespace removed and inner runs of spaces, tabs and line breaks collapsed
(`audio::bakedLineKey`). Lips, word times and captions come from the engine's own plan of the text, mapped piece by
piece onto the recording: the voiced span onto the voiced span, and pauses at commas and sentence ends onto the
recording's longest quiet runs (`audio::alignToClip`). A line without a file is synthesized with the voice's own
settings (`preset`, `pitch` and so on), with one warning per voice, so a game keeps talking while lines are missing.

Bake the files in the editor, never in the game build:

```sh
python3 tools/speech/bake_lines.py <game folder> [--voice irina] [--force] [--dry-run]
```

It collects lines from `audio/speech_lines.json` (`{"irina": ["line", ...]}`) and from every literal
`sound.say("...", {voice = "irina"})` in the game's Lua, strips VOCE markup (`+` stress, `*emphasis*`, `[pause 300]`),
and runs the voice's provider from `audio/speech_providers.json` without a shell, in the game folder.
`{text}` and `{out}` are replaced in `command` and `stdin`; `timeoutSeconds` defaults to 120. Existing files are
kept unless `--force`; `<baked>/index.json` lists key → text for review.

Piper (open neural TTS, runs on CPU; `pip install piper-tts`, voices from the
[Piper releases](https://github.com/rhasspy/piper/releases); check each voice's model card for its licence):

```json
{"voices": {"irina": {"command": ["python3", "-m", "piper", "-m", "voices/ru-irinia-medium.onnx", "-f", "{out}"],
                      "stdin": "{text}"}}}
```

Any other command line works the same way, for example a cloud TTS script that writes `{out}` with its own API key
from the environment. The key never goes into the game.

VOCE's own neural path works as a provider too: `aiverse_speech_say` (built with the engine on desktop) renders one line
with a Piper or Kokoro voice exactly as the game would, and `{markup}` hands it the line with its stress marks:

```json
{"voices": {"sveta": {"command": ["aiverse_speech_say", "--model", "voices/kokoro-ru.onnx", "--style", "voices/sveta.bin",
                                  "--lang", "ru", "--preset", "female", "--out", "{out}"], "stdin": "{markup}"}}}
```

### Neural voices on the device

A voice with `"neural"` renders its lines in the game with a Piper / VITS model through SYNAPSE (`engine/neural`):

```json
{"speech": {"voices": {"irina": {"neural": "voices/ru-irinia-medium.onnx", "lang": "ru", "rate": 1.0}}}}
```

Put the Piper voice (`<name>.onnx` and its `<name>.onnx.json`) in the game's content; `"speaker"` picks a voice of a
multi-speaker model, `"rate"` sets the tempo and `"volume"` the output peak (the formant settings do not apply).
Check the voice's model card: many Piper voices are trained on data with their own licence, so ship only voices
whose licence allows it. The model files are not part of the engine repository.

Kokoro voices (Kokoro-82M, StyleTTS2 + iSTFTNet, 24 kHz; clearly more natural than Piper medium) work the same way
with a style pack for the voice:

```json
{"speech": {"voices": {"sveta": {"neural": "voices/kokoro-ru.onnx", "style": "voices/sveta.bin", "lang": "ru"}}}}
```

Use the fp32 export of [onnx-community/Kokoro-82M-v1.0-ONNX](https://huggingface.co/onnx-community/Kokoro-82M-v1.0-ONNX)
(`onnx/model.onnx`, Apache-2.0; English and other languages, style packs `voices/*.bin`) and save the model's
`config.json` as `<model>.onnx.json`. Russian: the fine-tune [zaakirio/kokoro-ru](https://huggingface.co/zaakirio/kokoro-ru)
(voices sveta, masha, dima; weights OpenRAIL per its README, which has no LICENSE file: check the terms before shipping)
is exported with operators SYNAPSE does not run; copy its weights into the English graph once:
`python3 tools/speech/kokoro_graph.py kokoro-en.onnx kokoro-ru-model.onnx kokoro-ru.onnx` (same for the dima model).
The int8 exports are not supported. VOCE maps its symbols to Kokoro's set (English diphthongs as one symbol: oʊ → O,
eɪ → A, aɪ → I, aʊ → W, ɔɪ → Y; tʃ → ʧ, dʒ → ʤ; no length marks; Russian ɵ → o, ɭ → l), feeds `0 ids 0` without
padding (padding changes Kokoro's durations) and reads the per-symbol durations after the duration predictor's
Round / Clip, so lips and captions follow the audio as with Piper. Kokoro exports write torch.angle as Atan + two Where, which gives -pi
where training gave +pi for an imaginary part of exactly +0; the loader turns that Greater into GreaterOrEqual
(`kokoroAngleFix`), otherwise the voice whistles at 4.8 kHz. Kokoro is heavier than Piper medium (326 MB, 82M
parameters): in the cloud container on 4 lanes a 3.9 s line renders in about 4.4 s plus about 1.5 s to plan each new
line length, so bake lines (or `sound.prepare` them early) rather than rendering them while the player waits.

How it works (`engine/audio/speech/NeuralVoice.h`): the text goes through the VOCE front end (stress, numbers,
markup, Russian / English per word), the planned phones become the espeak-style IPA symbols the Piper voices were
trained on (`speech::ipaTokens`: stressed а → ɑ, ё → ɵ, unstressed а / о → ʌ, ч → tʃʲ, щ → ɕ, English oʊ / eɪ / ɹ / ɚ,
`ˈ` before stressed vowels, `ʲ` after soft consonants, the text's punctuation), then Piper phoneme ids. The model
also predicts how long every symbol lasts; VOCE reads that tensor (the one `piper_tts.patch_voice_with_alignment`
exposes) and retimes its plan to it, so lips, word times and karaoke captions follow the neural voice exactly.

Rendering runs on one background thread (`engine/audio/NeuralSpeechBackend.h`, half the CPU threads for the model):
a speaker's line starts once its audio is ready, the next queued line renders while the current one plays, and
`sound.prepare(text, {voice, speaker})` renders dialogue ahead. Measured in the cloud container on 4 lanes with
`ru-irinia-medium` (63 MB): a 3.8 s line renders in about 2 s, plus about 1 s for each new line length (SYNAPSE plans
per output length). The game client starts the render thread only when a voice uses `"neural"`; CMake
`-DAIVERSE_NEURAL_VOICES=OFF` leaves SYNAPSE out of the client. When the model cannot be read or fails, the voice falls
back to formant synthesis with one warning. Web builds without threads render on the main thread (the frame waits),
so bake the lines for the web. Phones: run time on Android / iOS is not measured yet; bake lead characters' lines
there until it is.

## Tests

`ctest -R speech` (front end, prosody, spectra, determinism, visemes), `ctest -R speech_audio` (audio engine,
`audio.json`, cache, 3D, speaker queues and captions, baked lines and their alignment), `ctest -R speech_lua` (Lua `sound` speech calls), `ctest -R speech_mcp` (MCP ops with a fake provider),
`ctest -R speech_neural` (IPA symbols against espeak, Piper ids, retiming, asynchronous neural voices with a fake
backend, Kokoro ids; with `AIVERSE_PIPER_MODEL=<voice>.onnx` also a real Piper voice, which `speech_mcp` previews too,
and with `AIVERSE_KOKORO_MODEL` + `AIVERSE_KOKORO_STYLE` a real Kokoro voice), `aiverse_ui_viewport_tests` (screen reader over RmlUi documents),
`ctest -R screen_reader_input` (shortcuts), `ctest -R system_speech` (Linux system voice, argv without a shell), `vivid_face`
(viseme blending), `compute_gpu_vulkan` / `_gles` / `_metal` (GPU twin).
