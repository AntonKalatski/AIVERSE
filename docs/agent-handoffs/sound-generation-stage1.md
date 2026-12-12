# Sound generation — stage 1 handoff (2026-12-12)

Branch `claude/project-thread-fqlwc9`, merged with main. Target release 4.1.0. Manifest
`docs/features/sound-generation.json`, roadmap `audio` / `sound-generation`.

## What landed
- `engine/audio/gen/`: `SoundProvider.h` (interface, caps, registry, like MotionProvider), `ProceduralSound.h/.cpp`
  (built-ins `sfx.procedural`, `music.procedural`; `generateSound`, `generateForBank`, request JSON), `SoundDescribe`
  (≈30 effect archetypes, EN + RU words, modifiers → `Synth` layers), `MusicCompose` (mood/style/tempo/bars/key →
  score of pad, bass, melody, drums stems with intensity thresholds), `NoteRender` + `NoteRenderMath.h` (closed-form
  per-frame renderer) and `GpuNoteRender.h` (GPU twin, `audio.note_render`, Tolerance 2e-3 / 70 dB).
- `AudioEngine`: `"generate"` on sounds (takes = variations) and music playlists (stems → layers + beat grid);
  `buildMusic` / `replaceMusic` / `musicPlaylist`; spatial `binaural` (ITD up to 0.66 ms, head shadow, below cue) and
  `doppler`; `setHeadphones` player override saved with settings. Non-binaural, no-Doppler mixing is unchanged.
- MARKUP: LivePatch Kind Sound targets `sound-gen:NAME`, `music-gen:NAME` (`engine/livepatch/SoundGenPatch.h`,
  `SoundGenHost.h`, client adapter in `apps/client/GameClientLivePatch.cpp`), packer `tools/agent_bridge/pack_sound_gen.py`.
- Editor/MCP: `audio_generate_providers`, `audio_generate_preview`, `audio_generate_sound`, `audio_generate_music`,
  `audio_generate_livepatch` (`apps/editor/core/SoundGenOps.cpp`); process providers from `<game>/audio/providers.json`
  (editor only, always baked), example `tools/audio/providers/elevenlabs_sfx.py` (not run: needs a key).
- Studio: `sound_generator` panel (on demand, dock-right), StudioTools group.
- Docs: `docs/game-format.md` audio.json, `docs/compute-gpu.md` "Audio generation", skill `aiverse-audio`.

## Tests run (Linux container, GCC Release, lavapipe)
Evidence: `docs/evidence/sound-generation-linux.json`, `docs/evidence/sound-generation-studio-web.json`.
- `aiverse_sound_gen_core_tests` PASS (binaural lag 40 frames, Doppler 1000 → 1211 / 851 Hz).
- `aiverse_livepatch_sound_gen_tests`, `pack_sound_gen_test.py`, `sound_gen_mcp.py` (aiversemcp) PASS.
- `aiverse_compute_gpu_vulkan` PASS: audio note render worst 4.48e-4, 105.3 dB.
- `GameClientLivePatch.cpp` compiles with and without `NDEBUG`.
- `aiverse_tests`: all existing audio tests that run here pass; 4 audio/view tests fail only because the
  container has no templates (`templates/skirmish`, `mushrooms`); 197 failures overall, all of that kind or other
  areas' data, not touched here.
- Guards: check_layers, genre-free, numeric mode, twin catalog, skills catalog/audit OK.
- NOT RUN: Mac quick gate, Windows, Android, iOS, web, native Studio GUI, a real external model.

## Next
- Mac quick gate on the merged tree (coordinator), Metal run of the note-render twin.
- Phones: generation time at bank load on Android A05s; consider caching generated PCM in the build.
- Music: more styles and longer forms (A/B sections), stingers from words; effects: more archetypes.
- MARKUP: device run of `sound-gen:` on pause with the bridge (only unit-tested here).
