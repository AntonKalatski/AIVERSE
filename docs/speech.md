# Speech synthesis (VOCE)

VOCE gives any character a voice from text inside the engine: no network, no recorded lines. Lips of VIVID faces
follow the phonemes, subtitles know when each word is spoken, and the same voices will read menus to blind players
(screen reader, release 4.2.0). Presentation only: the simulation never waits for or reads speech.

Status: stages S1 (synthesizer), S2 (GPU twin) and S3 (audio engine, `audio.json`, Lua) are in `main`. Talking
characters (S4), the screen reader (S5), external and neural voices (S6) and Studio / MCP (S7) follow.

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
through), `lang` (`ru`, `en`, `auto`).

The `"speech"` section also takes `"sound"` (default: the built-in `speech` sound on the voice bus, 8 at once,
music ducked by 40 %) and `"cache"` (synthesized lines kept for replays, default 64).

## How it works

`engine/audio/speech/Speech.h`: text → phonemes (`transcribe`) → durations and pitch (`plan`) → a control track of
2.9 ms frames (`controls`: F0 with an exact phase integral, harmonic amplitudes from a five-formant envelope, band-pass
noise kernels for fricatives, bursts and breath) → samples (`renderSample`). Each sample depends only on the track and
its index, so the GPU twin `engine/audio/speech/GpuSpeechRender.h` (catalog `audio.speech_render`, Tolerance 2e-3 /
70 dB; lavapipe 5.3e-6 / 129 dB) renders them in parallel. `visemeKeys` gives mouth keys in `vivid::Viseme` order at
every phoneme; `Utterance::words` gives word times and byte ranges in the source text.

Formant synthesis is clear but sounds synthetic. Lead characters will be able to bake voices from external models
(S6).

## Tests

`ctest -R speech` (front end, prosody, spectra, determinism, visemes), `ctest -R speech_audio` (audio engine,
`audio.json`, cache, 3D), `compute_gpu_vulkan` / `_gles` / `_metal` (GPU twin).
