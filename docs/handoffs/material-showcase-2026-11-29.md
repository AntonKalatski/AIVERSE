# Material showcase demo — handoff 2026-11-29

Branch: `feature/material-showcase-20261129` (worktree `.worktrees/material-showcase`), base origin/main 60144e734.

## What
- `tools/renderbench/material_showcase.py` — procedural generator (glTF + PBR textures + renderbench recipe + tour).
- `demos/material-showcase/` — README, `run.command` (BUILD_VOLUME build of `aiverse_renderbench`, stills, tour), `.gitignore` for generated `scene/`, `captures/`, `run.log`.
- `docs/evidence/material-showcase-20261129/` — five real Metal frames (JPEG from the PPM captures) and the hero report JSON.

No engine code changed.

## Evidence (real runs)
- Build: `cmake -S <worktree> -B $BUILD_VOLUME/AIVERSE-builds/material-showcase/renderbench-release -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DAIVERSE_BUILD_RENDERBENCH=ON`, target `aiverse_renderbench` — built, one existing `-Woverlength-strings` warning in ModelShaders.h:748.
- Run: `--profile full --camera N --warmup 240 --samples 30` (AIVERSE_BENCH_QUICK=1) on Metal Apple M3 Ultra, 1920×1080: cameras 0–4 `complete: true`, `lumaBackend: gpu`, `lumaComposedFrames: 275`, `dynamicGiBackend: cpu`, convergence ~678 ms, median gpuMs 3.24–3.95.
- Tour `--tour scene/tour.json`: exit 0.

## Findings
- Dynamic GI with `backend: auto` picks GPU, then `update()` throws "dynamicGI source publication failed" for this 6242-triangle scene with 4 lights (radius ≤ 14, also with distance 24 / radius 10). The bridge's `diagnostic()` text is not written to the report. CPU backend works. Owner: LUMA (docs/agents/lighting.md).

## Next
- LUMA owner: report `gpu.diagnostic()` on publication failure and fix the GPU path; then switch the recipe back to `auto`.
- Optional: tour video export in renderbench; devlog entry with these frames after merge (aiverse-devlog skill).
- Not run: merged-tree Mac quick gate (`run-tests.sh --quick`) — required before main by the integrator.
