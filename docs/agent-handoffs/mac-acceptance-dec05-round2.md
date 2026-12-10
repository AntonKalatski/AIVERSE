# Mac acceptance (batch B2) — round 2 results and round 3 fix, 2026-12-06

Round 2: Mac job 67-mac-acceptance-r2 on feature/mac-acceptance-r2-dec05 7f609072135e4efeff57e67635b7199a920bbc61
(squashed into main as dedc024e57), Apple M3 Ultra, Metal, arm64 Release. Five evidence reports committed as
docs/evidence/mac-accept-*-7f6090721.*.

| report | exit | result | recorded in |
|---|---|---|---|
| rt-metal | 0 | Denoiser (3 iterations, 5 passes), bounces 1/2/3 (mean path 1 / 1.315 / 1.344), glass, quality tiers, governor (level 6 under 1 ms) on Metal; G1 energy full 1.057 / hybrid 1.009; back-lit sheet none 0.998, paper 1.072, foliage anisotropy 0 1.051 (G1 band 0.85..1.15); foliage anisotropic 1.159 informational (view-dependent phase); no kernel or pipeline errors; cost SSR 0.59 ms, RT set 1.01 ms, denoiser 0.20 ms | rt-denoise, rt-shading-complete (platforms, performance) |
| gpu-metal | 0 | CTest 7 PASS / 2 SKIP (material_technique_frame, model_triplanar_frame need their opt-in fixtures); reflection probes on Metal ok (bake 108.4 ms, floor red via probe, blue without); AO cost 0.331 / 0.137 ms at 1600x900 | reflection-probes (implementation, platforms), prisma-ao-resolve (performance note; still not_run: no phone, other GPUs) |
| vivid-metal | 0 | VIVID Metal CTest 7/7, four stills, no pipeline errors | museum-vivid-shading (replaces the stale b578548a7 report) |
| fx-metal | 1 | SpectraFX / PHYSIS CTest 14/14 PASS. Wildfire: the simulation now runs (PHYSIS tick 259..859) but every frame had 0 flames. Cause in the fixture: default disaster rates burn a cell out in ~6 s and the 24 x 24 grid in ~12 s; the frames were taken at 12 s and 40 s. | record only |
| nereid-metal | 8 | Strict dual: the prewarm works (56 hold frames; all 11 down-transition frames encoded) but all 11 up-transition frames 20..30 fell back. Cause: renderbench never collected retired renderer targets; reflection pairs retired during the down transition stayed pending and Renderer3DReflect refuses the dual pair while more than two are pending. | record only |

## Round 3 fix (feature/mac-acceptance-r3-dec06 from origin/main 139da2913d)

- apps/renderbench/main.cpp: after each frame, collect retired renderer programs and targets (the GameClient,
  Studio, editor and FPS hosts already do). Placed in main.cpp so Bench.h (named in eight manifests) keeps the
  tested content of the recorded RT and probe reports.
- Wildfire fixture (job script, not in the repository): disasterConfig fuelConsumptionRate 0.0005 and
  fireSpreadRate 0.01; frames at 3, 8 and 20 s.
- Roadmap texts of rt-denoise, rt-shading-complete and museum-vivid-shading updated to the Metal results;
  statuses unchanged (their manifests still have not_run MCP / Studio / publishing / performance checks).

Syntax check of apps/renderbench/main.cpp here (clang -fsyntax-only, no errors). NOT RUN natively: the
renderbench retirement collection, the NEREID strict dual run and the wildfire frames — Mac job 68.
