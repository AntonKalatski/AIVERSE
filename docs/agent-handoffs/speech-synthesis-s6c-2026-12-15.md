# speech-synthesis (VOCE) — Stage S6c handoff (Kokoro voices through SYNAPSE), 2026-12-15

Owner: audio (SYNAPSE parts with the neural owner). Branch `claude/project-thread-56mb4r`. Stage commit `cc4acbcebc626c8cd6b6af275b5c675b191d86ff`.

## Done
- SYNAPSE (`engine/neural`): `STFT` lowered to a strided Copy of frames and a MatMul with a constant windowed DFT basis (exact at quarter turns so DC / Nyquist imaginary parts are exactly 0); `Atan` (PwOp 49, GLSL case 49). CPU fast paths in `runStepCpu`: stride-1 Conv as 4 channels x 8 columns register blocks (`convRowBlock`), MatMul rows (`matMulRow`), pointwise runs along the last axis (`pointwiseRun`); each element sums the same terms in the same order (`fastPathTest` bit-identical). Fold fix: a pending fold of the same node is read as Fold, not as an empty constant (crashed on Kokoro's BERT mask). `NeuralSession::create(std::shared_ptr<const NeuralModel>, ...)`.
- VOCE (`engine/audio/speech/NeuralVoice`): Kokoro config (`vocab`, 24 kHz, hop 600), `kokoroIds` (English pairs oʊ→O, eɪ→A, aɪ→I, aʊ→W, ɔɪ→Y, tʃ→ʧ, dʒ→ʤ; ɵ→o, ɭ→l, ɚ→əɹ, r→ɹ; no English length marks), `0 ids 0` without padding, style row = symbol count - 1, durations from the Clip after Round. `kokoroAngleFix`: the export's atan2 (Where(re<0, Where(im>0, atan+pi, atan-pi), atan)) gives -pi for im = +0 where torch.angle gives +pi; Greater -> GreaterOrEqual. Without it (and the exact STFT basis) the voice whistled at 4.8 kHz = sample rate / hop.
- SpeechPlayer / NeuralSpeechBackend / SpeechOps: voice key `style` (Kokoro .bin style pack), cached per path.
- Tools: `aiverse_speech_say` (tools/speech/say.cpp) renders a line with a Piper or Kokoro model; `tools/speech/kokoro_graph.py` copies a fine-tune's weights into the English Kokoro-82M graph (kokoro-ru export has Loop/If/TopK); `bake_lines.py` `{markup}` placeholder and resolved game path.
- Demo `demos/voce-speech`: voices neural / neural_male (ru sveta / dima from kokoro-ru, en af_heart / am_michael from Kokoro-82M), 14 lines baked; models not committed (voices/ ignored). Web build digests in site/manifest.json.
- Docs: docs/speech.md (Kokoro section), docs/neural.md (N8d), skill aiverse-speech, devlog 2026-12-15-voce-kokoro.

## Tests (real, Linux, Release build tree `$BUILD_ROOT`)
- ctest neural_tests (new stft_atan fixture max err 5.9e-6, stftExactTest, fast paths bit-identical), neural_policy_test, neural_motion_test, neural_image_test, speech, speech_audio, speech_lua, system_speech, speech_neural (82 checks with `AIVERSE_KOKORO_MODEL` + `AIVERSE_KOKORO_STYLE`: 3.9 s Russian line, word times from the model), speech_mcp, ecs_only_engine, msvc_string_limits, neural_mcp: 13/13 pass.
- aiverse_compute_gpu_vulkan (lavapipe): all neural rows PASS, spectral (STFT) max err 0, pointwise with Atan 2.1e-6.
- Kokoro-82M EN in SYNAPSE vs onnxruntime: same length, correlation 0.97. From onnxruntime's phase/magnitude features the SYNAPSE decoder matches at 87.8 dB SNR. Tone at 4.8 kHz above neighbours (2048-pt average): onnxruntime 0.6-3.8 dB, SYNAPSE before fix 11-33 dB, after fix -3.8 (en) / 3.5 (ru sveta) dB.
- check_numeric_mode ok, check_twin_catalog OK (199), check_feature 0 errors, site feed + check 0 errors. MinGW / em++ / clang++ -Wall -Wextra -Werror -fsyntax-only on changed engine files clean.
- Web demo (Emscripten 6.0.13, 13.6 MB) in headless Chromium: neural voice audible (peak 0.69), visemes and caption follow words; first frame 9.1 s cold / 6.2 s repeat (SwiftShader).
- Speed: 3.9 s line in about 4.4 s on 4 lanes once planned; first run of a new length about 10 s including model load and planning.
- NOT RUN: Mac, Windows, Android / iOS, live Kokoro in the browser, GPU backend for Kokoro.

## Next
- kokoro-ru licence: README says OpenRAIL, no LICENSE file; confirm before a commercial release.
- Real-time Kokoro on device: plan reuse across lengths (bucketed padding breaks durations; needs masking), GPU backend run.
