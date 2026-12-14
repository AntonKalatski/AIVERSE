# speech-synthesis (VOCE) — Stage S8 handoff (demo, devlog, roadmap), 2026-12-14

Owner: audio. Branch `claude/project-thread-56mb4r` (main frozen until the v4.1.0 tag: land after the freeze). Demo commit `71929d3d2bf42d65ec3e32340d59a78edfd9ce44`.

## Done
- `demos/voce-speech`: one map, `audio.json` with nine voices (presets + `crowd` with `vary`), `scripts/view/speech.lua` (lines, voices, seed, speed, speaker queue; face from `sound.speaking` visemes, karaoke caption from `sound.caption` with VOCE markup stripped for display), `ui/hud/speech.rml`. Rules need `victory: survive 86400` (one player otherwise wins at once).
- Devlog entry `docs/devlog/entries/2026-12-14-voce-voices-demo.json` (frames in `docs/devlog/media/2026-12-14-voce-voices-demo/`), roadmap `audio/speech-synthesis` and `audio/screen-reader` set to done (date 2026-12-14; refresh the date at landing), feed regenerated, `build.py check` 0 errors.
- Fix: `apps/client/ClientUi.cpp` lacked `engine/ui/UiScreenReader.h`; the S5c handoff's claim that ClientUi.cpp.o compiled was wrong (stale object). AiverseGame now builds.

## Tests (real)
- Native: AiverseGame on Vulkan (lavapipe, Xvfb) with the demo: frame with an open mouth and a highlighted caption word; `AIVERSE_AUDIO_CAPTURE` mix has the line (16.0-19.5 s, RMS 0.05-0.09) and the screen reader's voice after turning it on in the pause menu (29-31 s).
- Web: `aiversebuild --project demos/voce-speech --target web` with Emscripten 6.0.13: 11.1 MB. Chromium (SwiftShader WebGL2) with `?map=0`: first map frame 12.1 s cold, 8.1 s repeat; after Speak the browser's audio output peaked at 0.33 (analyser on the destination), mouth and caption follow the words. The built folder is kept in project files (speech-synthesis/s8/web-demo) for publishing at landing.
- NOT RUN: phones, Safari, Firefox; Mac; native Studio.

## Landing (after the freeze)
- Squash the branch onto fresh main, rerun feed, publish the site and put the web build at `gh-pages:demos/voce-speech/` (link in the devlog entry).
- On-device neural voice: SYNAPSE runs Piper on branch claude/project-thread-xz5vd8 (data-dependent sessions). Next VOCE step: a provider mapping VOCE phonemes to the voice's phoneme_id_map, after both branches land.
