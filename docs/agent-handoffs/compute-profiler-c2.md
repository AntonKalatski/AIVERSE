# compute-profiler — stage C2 handoff (twin bench)

Branch: claude/project-thread-hippqu. Stage commit: cf469ee153c1ee09a55d5117c64950add73064cc (on C1 827bb6de).

## Done
- `engine/compute/TwinBench.h`: `TwinBenchCase` interface, `runTwinBench(device, cases, options)` and
  `twinBenchJson`. Per size: CPU wall (median/p95), GPU timeline from `GpuComputeScope` timestamps, submit-to-
  completion wall, read-back time, speed-up = CPU / (wait + read back), parity by the twin's contract.
- `apps/twinbench/TwinBenchCases.h` (engine + library twins, so it lives in apps/): `noise.integer_noise` (fractal
  2D), `grid.fields` (squared distance; library grids cap at 262,144 cells), `spatial.jump_flood`, `nav.orca`.
  No `Fixed` representation access (numeric_mode_debt stays clean).
- Runners `aiverse_twin_bench_vulkan` / `_gles` (Linux) / `_metal` (macOS) with `--only --reps --sizes --json`;
  exit 1 on a parity break, 77 when the backend is missing. Software rasterizers are flagged in text and JSON.
- `docs/compute-gpu.md` "Twin bench".

## Tests (real, Linux x64 GCC Release, Mesa 25.2.8 installed in the container: lavapipe Vulkan 1.4, llvmpipe GLES 3.2)
- `ctest -R "twin_bench|compute_profile|compute_twin_catalog"` -> 4/4 passed.
- Full run `--reps 3 --sizes 2`: all 8 rows bit-identical on both backends. Vulkan GPU timestamps resolve (GPU ms is
  close to the wait time); GLES on llvmpipe has no scope timestamps, shown as `-`.
- Software-GPU numbers are NOT performance evidence (example, Vulkan lavapipe: jump flood 1024^2 CPU 212 ms vs
  wait 96 ms; ORCA 4,096 agents CPU 5.7 ms vs 15.8 ms).
- NOT RUN: `twin_bench_metal` (needs the Mac gate), Android.

## Next
C3: Studio Compute Profiler panel (Live / Compare / Coverage), `studio.computeProfile` RPC, MCP tool, skill.
