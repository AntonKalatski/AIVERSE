---
name: aiverse-audio
description: Set up AIVERSE game sound - audio.json sounds, buses, groups, spatial settings, music sets, event bindings, synth sounds, sound and music generated from a description (providers, MARKUP live edits, headphone 3D), verified without hardware by recording the mix.
---

# Audio

Format: `docs/game-format.md` "audio.json" (presentation only - never reaches the simulation).

1. Import files with `asset_import` (ogg); `game_file_read` / `game_file_write` the game's `audio.json`.
2. Structure: `volume` per bus (master, sfx, ui, voice, music, ambient), `spatial` (distances, air absorption, reverb), `groups` (max voices, steal), `sounds` (files with pitch range, maxInstances, cooldown, priority, near/far variants, `synth` for placeholder blips), `music` sets (menu, match, battle; shuffle, loop).
3. Bind sounds to game events (per type, weapon, ability) as the format describes; unknown names only warn, so re-read warnings after every edit.
4. Verify without speakers: run the client with `AIVERSE_AUDIO=null` (real audio thread, no hardware) and `AIVERSE_AUDIO_CAPTURE=mix.wav`, play a short match (`AIVERSE_FAST_FORWARD`, `AIVERSE_EXIT_AFTER_FRAMES`), check the recorded mix is not silent and not clipped.
5. Mix: voices and alerts above effects (`priority`, buses); big battles limited by `groups` so they stay readable.

Runtime library: none. Workflow over the game's audio data.

## Ordered repeated selection voices

Set `types.<id>.repeatSelect` in audio.json, for example
`{"sound":"annoyed","count":3,"order":"sequential","cycle":true,"window":0}`.
The named sound's files play in order starting at the threshold; with cycle
enabled, the next click after the last variant returns to the normal selection
voice. Zero or omitted window disables timeout for sequential mode; a positive
window limits the sequence. Existing random mode remains the default.

Use the existing game_file_read/write operations, then read the saved JSON
back. Verify repeated selection of the same entity, switching/clearing
selection, and an issued order. Record audio through the null-device capture
workflow above; inspecting JSON alone does not prove the audible sequence.

## Studio authoring

Open **Project Data** from the command palette, enter `audio.json`, and Load.
Edit the existing file, Save, and check the reloaded value. Invalid JSON or an
externally changed original is rejected and leaves the draft available. Discard
draft before loading another file. Saves use the shared game_file_read/write
owner and are immediate, outside Map and Project Undo; restart the game to
apply audio settings. This generic panel does not validate audio semantics.

## Sound and music from a description

No file needed: `"generate": "<words>"` on a sound or a music playlist (format: `docs/game-format.md`
"Sound generation"). English and Russian words; built-in providers `sfx.procedural` (effects,
ambience) and `music.procedural` (adaptive stems pad/bass/melody/drums with intensity) are
repeatable, offline and run at load in every build.

1. `audio_generate_providers` — ids, capabilities, effect archetypes, moods and styles the built-ins know.
2. `audio_generate_preview` — `{"text", "kind": "effect|ambient|music", "seed", "variations", "bpm", "bars", "key"}`
   returns WAV (base64) per take/stem, peak/RMS and the plan (archetype, mood, tempo). Listen or check
   the numbers before saving.
3. Save: `audio_generate_sound {"name", "text", "mode"}` / `audio_generate_music {"name", "text", "mode"}`.
   `describe` (default) keeps the words in audio.json; `bake` writes WAV files under `sounds/gen/` / `music/gen/`
   and normal `files` / `layers` (required for external providers); `synth` (effects) writes the
   editable `synth` layers. The bank is validated before it is written; re-read warnings.
4. External models: `<game>/audio/providers.json` `{"providers": [{"id", "command", "kinds", "timeoutSeconds"}]}`;
   the command gets a request JSON path, writes audio into its `outDir` and prints one JSON line with
   `stems`. Example: `tools/audio/providers/elevenlabs_sfx.py` (needs its own API key). Editor only:
   always bake.
5. MARKUP on pause: `audio_generate_livepatch {"target", "name", "text"}` builds the packet for target
   `sound-gen:<name>` / `music-gen:<name>`; the paused game regenerates and previews it, Accept keeps
   it, the carry-over writes audio.json. `tools/agent_bridge/pack_sound_gen.py` does the same from a shell.
6. Headphones: `"spatial": {"binaural": true, "doppler": 1}` — per-ear delay, head shadow, below/behind
   colouring, and pitch shift of moving sources. The player setting overrides `binaural`.

Studio: **Sound Generator** panel (command palette): effect / ambience / music tabs, takes with
waveform and playback, stem player with an intensity slider, save as description / files / synth,
copy a MARKUP patch.
