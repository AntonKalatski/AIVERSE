# Audio phase precision in browser twins

5.0 GPU twins. Branch `claude/project-thread-fqlwc9`, synced with main at
`70af99c1c2998e8a4e6ceef1fdfe9ece9cc72037`. Reproduced synthetic/chunked
max error 0.00245 on Apple Metal in Chrome. Stabilize the unmodulated phase
across CPU and GPU using a per-note wrapping phase increment. Preserve chunk
independence, the 0.002 / 70 dB limits, score format, and the 32-byte GPU record.
Verify analytical frequency, deterministic sample access and GPU readback.

## ab9920de4c5137fa113199d785f93d34a18aec00

- CPU and GPU changes in engine/audio/gen/{NoteRender.cpp,NoteRenderMath.h,GpuNoteRender.h}.
  Regression cases in tests/audio/sound_gen_core.cpp and tests/render/compute_gpu_audio_fixture.h.
  See docs/compute-gpu.md and docs/evidence/webgpu-note-phase.json with its log.
- sound_gen_core passed. Native Metal synthetic/chunked max error 0.000266
  and PSNR 111.1 dB, long/chunked 1.79e-7 and 148.1 dB.
  Chrome WebGPU on Apple Metal passed 21/21, no missing shaders or skips.
  Synthetic/chunked 0.000357 and 108.7 dB, long/chunked 2.09e-7 and 146.9 dB.
  Used the strict runner from 03287e4885 and locally refreshed WGSL (43 compute
  entries added to the old pack via glsl-tool and Tint, including SYNAPSE).
- CPU renderScore (144000 frames, 64 notes, medians of 11) baseline/current
  86.14/92.71 ms on this run, 93.78/89.15 ms on the previous run. Timings
  varied in both directions. No speedup claimed. Numeric and twin audits passed.
- Next run native Vulkan and GLES on hardware and regenerate shipped packs
  with the current shaders before distribution. No pack binary committed.
