# Offscreen native note phase validation

Plan on `claude/project-thread-fqlwc9`, continuing `88e5b10102` at
`129cd08ddbab741d7b23b41909127ec1794e44e2`. This includes main
`cec3f65ba5`. The roadmap entry `audio/webgpu-note-phase` is in progress.
Use the same offscreen Vulkan and GLES setup as LIQUA F22
`d4d3580da5`, rebuilding with the current renderer and note phase sources.

Execute only the existing `runAudioNotes` comparisons, requiring hardware
support, all music stems and both long and synthetic chunking cases.
Retain the original per-stem limits of 0.002 peak error and 70 dB PSNR.
No playback, media capture, APK install, surface display, wake operation,
pack publication or unrelated compute suite. Record sanitized numeric
output, process status and binary checksums. Verify the device copies
before execution and before removing only our own temporary files.

## Reproduction and follow-up plan

On the original code Vulkan passed all 25 rows. GLES stopped at
`happy adventure/pad` with peak error 0.326 and PSNR 13.0 dB. A separate
offscreen diagnostic showed zero output for single sine voices across
all tested harmonic counts. An all-noise note matched the reference
exactly. Changing the shader's nested array lookup to explicit four-lane
groups in a temporary build restored 25/25 GLES rows.

Use the same explicit groups in the shared shader, keep all offsets and
the CPU reference, reject non-finite results in the comparison and
repeat the two offscreen runs. Check Metal and refreshed WGSL as available.

## Implementation and verification

Code and test SHA `72c2592143a43e464987d346cee817f262c130d8`.
[Recorded commands](../evidence/webgpu-note-phase-android.json)
and [complete per-case results](../evidence/webgpu-note-phase-android.log.txt).

- `engine/audio/gen/GpuNoteRender.h` selects one of four named amplitude
  vectors before indexing the lane. This preserves the 112-byte instrument
  layout and the 32-byte note. CPU composition and synthesis are unchanged.
- `tests/render/compute_gpu_audio_fixture.h` now rejects non-finite samples
  on either side before accumulating error. A focused check injected
  NaN and infinity on CPU and GPU inputs. All four checks threw as required.
- `docs/compute-gpu.md` records the layout and the GLES issue.
  `docs/features/webgpu-note-phase.json` retains the historical browser
  and Metal runs separately from the current report.

For each backend the existing `runAudioNotes` fixture rendered 23 stems,
one 288,000-frame chunked long note and one 144,000-frame chunked score
with 400 notes. Every one of the 100 comparisons met the original
0.002 peak error and 70 dB minimum PSNR limits. Worst values came from
the synthetic score.

| Backend | Rows | Long peak error | Long PSNR dB | Worst peak error | Worst PSNR dB |
|---|---:|---:|---:|---:|---:|
| Android Vulkan | 25/25 | 4.52e-7 | 137.0 | 0.000372 | 108.3 |
| Android GLES | 25/25 | 4.52e-7 | 137.0 | 0.000372 | 108.3 |
| Native Metal | 25/25 | 1.79e-7 | 148.1 | 0.000266 | 111.1 |
| Chrome WebGPU on Metal | 25/25 | 2.09e-7 | 146.9 | 0.000357 | 108.7 |

### Reproduction and scope

The Android runs used a physical arm64 handset, NDK API 26, C++20,
`-O2 -DNDEBUG`, float mode, the current GL and Vulkan renderer sources,
and cached glslang and SPIRV-Tools checked against `42f3b4af2c`. Both
test entry points in `tests/render/compute_gpu_{vulkan,gles}.cpp` were
copied unchanged into an isolated build directory. A local
`compute_gpu_fixture.h` included the repository audio fixture and
dispatched only `runAudioNotes`, failing unsupported kernels or exceptions.
Each executable ran once per backend on the fixed code. Vulkan used an
empty window descriptor and GLES used an 8 by 8 EGL pbuffer. No playback
or capture was involved. The device SHA-256 matched the scanned local
binary before execution and again before removal. Both returned zero.
The recorded verification rechecks those captured results against the
binary digests, exact 25 case names, frame and note counts for both
chunked cases, finite bounds and process status. It does not rerun ADB.

On macOS the same focused selector ran the native Metal entry point
with freshly compiled `GfxMetal.mm`. The current shader text was hashed
with `vk::glslTextHash`. The local default Tint lacked SPIR-V support.
Using a build with the SPIR-V reader and sampler mapping support,
`tools/webgpu/wgsl_corpus.py` and `tools/webgpu/wgsl_pack.py` produced a
3,984-byte single-program pack with compute key `ec8bf24f4312a828`.
The Emscripten test used the WebGPU test entry point limited to
`audio-notes` and the current WebGPU backend. A local-only copy of
`tools/webgpu/record_misses.mjs` restricted serving and page requests
to loopback. A temporary Chrome profile ran
`--check-twins 1 --require-adapter metal --query '&only=audio-notes&log=1'`.
It reported 1/1 families, zero skipped and zero misses. The evidence
command reran native Metal and Chrome. The cached offline
`sound_gen_core`, numeric audit and compute catalog checks passed too.

Next regenerate the distribution WGSL pack with the new kernel and
run the complete browser suite as part of release integration. Only
the audio family ran in this stage. No pack binary or APK is committed.
No publication, full browser run or combined Mac gate is claimed.
