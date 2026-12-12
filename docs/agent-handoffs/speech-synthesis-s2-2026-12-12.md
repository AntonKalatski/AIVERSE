# speech-synthesis (VOCE) — Stage S2 handoff, 2026-12-12

Owner: audio. Branch `claude/project-thread-56mb4r`. Tested commit `3c0026cfa89be2dac7b7dbf83363d44b18160786`. S1 is in main (253f2910, #509).

## Done (S2: GPU twin)
- `engine/audio/speech/GpuSpeechRender.h` — `GpuSpeechRender::render(device, track, frames, harm, noise, out, first, count)`: one invocation per output sample, kernel body shared by Vulkan / GLES 3.1 / Metal through `spatial::gpuKernelSource`; `gpuPackFrames(track)` packs (phase0 / 2pi, f0a, f0b, noiseMod) per frame. Phase in cycles, wrapped per harmonic; noise hash integer and identical to the CPU.
- Catalog rows: `audio.speech_render` (Tolerance), `audio.speech_text` and `audio.speech_controls` (Exempt, `GPU-TWIN: exempt` markers in `SpeechText.cpp` / `SpeechRender.cpp`, reasons in `docs/compute-gpu.md` "Speech synthesis").
- Fixture `tests/render/compute_gpu_speech_fixture.h` (in `compute_gpu_fixture.h`; `aiverse_compute_gpu_{vulkan,gles,metal}` link `aiverse_speech`).

## Tests (real)
`python3 tools/agents/evidence.py --id speech-synthesis-s2-gpu-vulkan -- $BUILD_ROOT/aiverse_compute_gpu_vulkan` on Linux lavapipe (mesa 25.2): all compute twins PASS; speech: seven presets, max abs error 5.3e-6, min PSNR 129 dB (tolerance 2e-3 / 70 dB) — `docs/evidence/speech-synthesis-s2-gpu-vulkan.json`. S1 CPU tests unchanged (code changes in S2 are comments only in the CPU files). GLES and Metal: NOT RUN. `check_twin_catalog.py`: no new errors (12 pre-existing errors on main from XR/UI headers belong to other threads).

## Next
S3: `AudioEngine::playClip` for generated clips, `voices` in `audio.json`, synthesis cache by hash of text + voice, bake of lines at build time, Lua `speech.say`.
