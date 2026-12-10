# Mac acceptance (batch B2) — round 1 results and round 2 fixes, 2026-12-05

Round 1: Mac jobs 65r / 66r on feature/mac-acceptance-dec05 b578548a716fc5aa5102fe27af474a940c77280f
(main f723e550b + rt_subsurface_check.py; squashed into main as ff025b5d4e), macOS, Apple M3 Ultra, Metal,
arm64 Release. Five tools/agents/evidence.py reports, all committed under docs/evidence/mac-accept-*-b578548a7.*.
Only the VIVID report exited 0; the other four contain real passing results but exited non-zero, so they are
records only and are not listed as pass evidence.

## What ran and what it showed

| report | exit | result |
|---|---|---|
| rt-metal | 1 | Every renderbench run complete on Metal. Denoiser kernels ran (denoise True, 3 iterations, 5 passes). Multi-bounce MSL: bounces 1/2/3, mean path 1 / 1.315 / 1.344. Glass layers on. Quality low/medium hybrid, high hybrid + hit AO, ultra full + hit AO. Governor: frame timer, 0.998 ms, level 6 after 6 changes under a 1 ms budget. G1 energy: full 1.057, hybrid 1.009 (band 0.9..1.1). Back-lit sheet: none 0.998, paper 1.072, foliage hybrid 0.934, foliage full **1.159**. Cost (GPU ms, built-in scene): SSR 0.59, full RT set 1.01 (RT over SSR 0.41); denoiser 0.20, one a-trous iteration saves 0.13. Exit 1 came from the harness: its error scan counted the per-run warm-up line `[postfx] rayTracedReflections inactive: no traced geometry yet` (31 lines, one per run before the TLAS exists), not a kernel or pipeline error. |
| gpu-metal | 1 | CTest 9: client_hybrid_ao_frame, prisma_compositor, prisma_new_effects, reflection_probes_unit, additive_blend_frame, prisma_compositor_metal, lens_metal_frame PASS; material_technique_frame and model_triplanar_frame SKIP (their opt-in fixtures were not enabled). Reflection probes on Metal by the test's own criteria: baked 1, active 1, no error, bake 111.6 ms; probe floor rgb 0.839/0.043/0.059 (red ceiling through the probe), off floor 0.059/0.236/0.875 (blue hemisphere). The verdict line never printed: on macOS platform::run ends the process without returning to main, so the test's final printf and exit code were lost (exit 0 regardless of the checks). PRISMA AO cost at 1600x900: 0.212 ms (top-down camera), 0.166 ms (grazing). |
| fx-metal | 1 | CTest 14/14 PASS: spectrafx_cpu_gpu_parity, spectrafx_metal_gpu / _billboard / _rhi / _scene / _allocator / _volumetric_scene, spectrafx_functional_volume, spectrafx_contract, spectrafx_entity_effects, physis_nature_presentation / _runtime / _cues / _stress. PHYSIS wildfire frames: the client started the nature presentation, but the simulation stayed at tick 1 (0 flames). Cause in the fixture: the map had one player and no units, so the match ended at once (the fast-forward loop and the client stop when the result is set). |
| nereid-metal | 8 | nereid_governor_metal_dual FAIL: "required dual frame fell back at 4". Cause: the dual fresh-reflection pipeline was created only when the first transition frame asked for it, and its RGBA16F variant is compiled asynchronously on Metal, so the first transition frame(s) fell back to the single target. |
| vivid-metal | 0 | VIVID Metal CTest 7/7 PASS; renderbench stills (group, face, eyes, hair) of procedural busts and a figure complete on Metal, no pipeline errors; GPU medians 1.30–2.28 ms. No MetaHuman packages on the build volume. |

The foliage full ratio 1.159 is view dependence, not a shading mismatch: foliage has an anisotropic phase
(g 0.35). The reflected ray looks at the sheet from below, closer to the light direction, and sees more
forward-scattered light than the camera. Isotropic or nearly isotropic cases agree: none 0.998, paper (g 0.1)
1.072. Round 2 checks foliage with anisotropy 0 and reports the anisotropic preset for information only.

## Round 2 fixes (feature/mac-acceptance-r2-dec05 from origin/main 5746e50381)

- engine/render/Renderer3D.{h,cpp}, Renderer3DReflect.cpp: the dual pipeline is prepared (created and the
  Metal HDR variant warmed) once a tagged NEREID water surface has been reflected, not at the first transition
  frame; it is still used only while a transition asks for a secondary target. New read-only
  Renderer3D::nereidDualReflectionWarm().
- apps/renderbench/Bench.h: dual validation repeats the last warm-up frame (at most 600 times) until that
  pipeline is warm; rows report nereidDualWarmHoldFrames.
- tests/render/reflection_probes_gpu.cpp: verdict and AIVERSE_TEST_CHECK in the shutdown callback, as
  planar_mirror does, so a failed probe check fails on macOS too.
- tools/renderbench/rt_subsurface_check.py: a JSON object of subsurface fields is accepted
  (foliage with anisotropy 0).
- Job fixtures (not in the repository): the wildfire map has two players with one unit each; the RT error scan
  ignores the warm-up "no traced geometry yet" line.

Here: clang -fsyntax-only of Renderer3D.cpp, Renderer3DReflect.cpp and reflection_probes_gpu.cpp (no errors).
renderbench main.cpp syntax check stops only on its build-time revision defines. Nothing native ran here.
Next: Mac job 67-mac-acceptance-r2 (rt, gpu, fx, nereid reports again); VIVID is not repeated.

## State at integration (owner request: integrate before job 67 returns)

Round 2 fixes are NOT RUN on Metal. Mac job 67-mac-acceptance-r2 is queued (batch 70). Until its log is back:

| item | status |
|---|---|
| RT denoise / multi-bounce / glass / quality / governor on Metal | round 1 checks passed; recorded report exited 1 (harness scan) — NOT RUN as a passing report |
| G1 energy, G1/G2 back-lit subsurface (foliage anisotropy 0) | round 1 numbers above; strict foliage-iso case NOT RUN |
| Reflection probes on Metal (test now fails from shutdown) | NOT RUN with the fixed test |
| PRISMA / probe CTest, Metal frame tests, AO cost | round 1 passed; report exited 1 — NOT RUN as a passing report |
| SpectraFX / PHYSIS CTest | round 1 14/14 passed; report exited 1 — NOT RUN as a passing report |
| PHYSIS wildfire frames (two-player map) | NOT RUN |
| NEREID strict dual with the prewarm fix | NOT RUN (round 1 FAIL at frame 4) |
| VIVID Metal CTest + stills | round 1 PASS (report recorded; stale for strict freshness after main moved), rerun in 67 |
| Renderer3D / renderbench / probe test changes | syntax-only here; NOT RUN natively, not in a Mac quick gate yet |

Manifest checks were changed only where a passing report exists (museum-vivid-shading); everything else keeps
its earlier status.
