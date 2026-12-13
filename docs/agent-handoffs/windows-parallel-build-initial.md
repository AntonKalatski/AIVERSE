# Windows build: compile a game in parallel with Visual Studio

Base: main at 4f4790e0c5. Code: `tools/aiversebuild/main.cpp`, `tests/tests_services_build.inc` (branch `perf/windows-build-parallel`; the cap divisor changed in the third commit, the measured binary is that commit's code).

## Problem

On a Windows host `buildWindows` ran `cmake --build <dir> --target aiverse_client --config <cfg>` with no `-j` and no per-file parallelism, so MSBuild compiled one file at a time (one cl.exe). Every other target passes `-j`. The exported `build.bat` had the same gap. A cold Release game build took about 28 minutes on a 24-core machine.

## Change

- Configure: `"-DCMAKE_VS_GLOBALS=UseMultiToolTask=true;EnforceProcessCountAcrossBuilds=true"`. MultiToolTask runs the files of one project in parallel; EnforceProcessCountAcrossBuilds makes `CL_MPCount` one cap across all projects of the build.
- Build: `-j <jobs> -- /p:CL_MPCount=<n>`. `-j` alone does not cap MultiToolTask, and its default (one cl.exe per logical processor) needs about twice the memory of the measured cap of 16.
- `n` comes from the new `msvcCompileJobs`, shaped like `androidCompileJobs`: `--jobs` given: used as is; otherwise physical memory / 2 GB, at least 1, at most the job count. With 1.5 GB (cap 21 on 32 GB) a Debug build peaked at 28.6 GB committed for only 2% more speed, so the cap was lowered.
- `MSBUILDDISABLENODEREUSE=1` is set for the build: with `-j`, MSBuild otherwise leaves its worker nodes running after the build. `-- /nodeReuse:false` did not stop that; the variable did (no nodes left).
- `build.bat` (exported when no Windows compiler is found): `setlocal`, the same configure flag, `set MSBUILDDISABLENODEREUSE=1`, `-j %NUMBER_OF_PROCESSORS%` and `CL_MPCount` = half the logical processors (at least 1). The script runs on an unknown machine, so the cap is based on processor count, not memory.

MinGW cross-compilation, macOS, Linux, web, Android and iOS are unchanged.

## Measurements (experiment build of aiversebuild, same flags)

order-upgrade demo, cold Release, Windows 11, i9-14900HX (32 logical processors), 32 GB:

| variant | wall | peak cl.exe | peak committed memory |
|---|---|---|---|
| serial (before) | 28.1 min | 1 | 12.6 GB |
| `-j 32` only | 18.4 min | 11 | 14.4 GB |
| MultiToolTask, CL_MPCount=16, no `-j` | 8.7 min | 16 | 20.8 GB |
| `-j 32` + MultiToolTask + CL_MPCount=16 | 7.0 min | 16 | 20.7 GB |
| aiversebuild of this branch with a 1.5 GB divisor (cap 21) | 6.7 min | 21 | 24.6 GB |
| **aiversebuild of this branch, no `--jobs` (cap 15)** | **7.1 min** | 15 | 21.7 GB |

The last row is this branch's aiversebuild (MSVC Release build of the tool), a cold Release build of the order-upgrade demo: exit 0, the game exe produced, `CL_MPCount=15` in the build command, no MSBuild, cl or link processes left 30 s after the build. Serial again at the end of the series: 27.1 min (drift 4%).

Debug, cold: serial 23.8 min; this branch (cap 15) 4.7 min, peak 23.5 GB committed; cap 21 4.5 min, peak 28.6 GB. Rebuild with no change: 0.3 min.

## Tests

- Run: `aiverse_tests aiversebuild_windows` (Windows, MSVC Release, Ninja) on a local tree with #379 and #380 combined: `aiversebuild_windows_build_is_parallel` passed, 10 checks, 0 failed.
New source test `aiversebuild_windows_build_is_parallel` checks that `buildWindows` and the generated `build.bat` carry the VS globals, `CL_MPCount`, `MSBUILDDISABLENODEREUSE` and `-j`.

## Run and not run

- Run: MSVC Release build of aiversebuild at this commit; cold Windows Release game build with it (table above).
- Run: the checks of `aiversebuild_windows_build_is_parallel` replicated outside the test binary against this `main.cpp` (all hold). The test itself was not run: it lives in the editor test binary, which was not built.
- Run: the `CL_JOBS` lines of `build.bat` under cmd.exe (32 logical processors give 16; the quoted `CMAKE_VS_GLOBALS` argument keeps its `;`).
- Not checked: a machine with 16 GB or less, a full `build.bat` build, the Mac quick gate.
- Known: a Debug build leaves one `mspdbsrv.exe` (the MSVC PDB server) running after the build; it exits on its own after idle. Not changed here.

## Next step

Build and run the editor tests (the new test), then the Mac quick gate on the merged tree.
