# CI on main stable — stage 12 (2026-12-14)

- Stage commit: d6ba9cc59c571e93f6c1cf4d1c1bef000fc46c40 (branch claude/perf-gpu-time)
- Main CI 49213760453 (00593d02): Linux gcc/clang rt_reflections_vulkan now pass (stage 11); Windows Package
  passed the Spectra MSL step; remaining failures fixed here:
  - Determinism: fps_survival x64 gcc + MinGW = 17589085370063941450 (seed 1), clang / arm64 gcc / macOS =
    7990082785908748140. Reproduced locally with gcc vs clang Release; temporary per-tick checksum + sectioned
    dump (not committed): first divergence tick 1, section game.hostSystems, actor loot ids 117+ (building loot
    positions). engine/actor/ActorBuildings.cpp drew spot and offsets in one unsequenced `+` expression.
    After the fix gcc and clang agree: seed 1 7990082785908748140 winner=76, seed 3 11303858975834287074
    winner=61, seed 7 5416167971997890004 winner=60.
  - Windows render_model_parallel_jobs 0xc0000409 (recurring since 3.3): a thrown CHECK in main aborted. The
    2.32 s runtime matches the 2 s wait for two active workers: one worker could finish busy0 (10 ms) and take
    busy1 before the second thread started. Busy imports now hold until released; main catches and prints.
    Evidence: 10/10 runs, and 10/10 pinned to one core (taskset -c 0), gcc Release.
- Perf (ci-perf-regress): runs 49226517848 / 49227714161 showed p50 exactly 10.00 ms vs baseline 8.33 ms on
  every pose: wall-clock pacing follows the display refresh. pose_regress.py now times the GPU frame span
  (gpuPasses, Metal) and does not compare against a baseline of the other source; tests/perf/pose_regress_test.py
  ok. Image changes on entry/corner in 49227714161 (main 401be732) are to be rechecked after the new baseline.
- Not run: MSVC, macOS GPU timing (next perf run + baseline dispatch).
- Next: land, dispatch perf-regress update_baseline, check the next push compare and main CI determinism.
