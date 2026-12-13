# Windows build: the MSVC PDB server exits 30 s after the build

Base: main at 35a95f7cf8. Branch `fix/aiversebuild-pdb-server-idle`, code commit 31c7a32e28 (`tools/aiversebuild/main.cpp`, `tests/tests_services_build.inc`).

## Problem

A Debug Windows game build (`aiversebuild --target windows --config Debug`, also from the Studio Build panel and every MARKUP build) compiles with `/Zi`. `cl.exe` then starts the shared PDB server `mspdbsrv.exe -start -spawn`, which by default exits only 10 minutes after its last client. So after every Debug build one `mspdbsrv.exe` stays behind, holding memory; Studio users see it outlive the build job. Release builds have no `/Zi` and do not start it.

## Change

- `buildWindows` sets `_MSPDBSRV_=-shutdowntime 30` next to `MSBUILDDISABLENODEREUSE`, unless `_MSPDBSRV_` is already set (a user value wins). `mspdbsrv.exe` reads its switches from this variable when `cl.exe` spawns it.
- The exported `build.bat` gets the same line: `if not defined _MSPDBSRV_ set _MSPDBSRV_=-shutdowntime 30`.
- 30 s, not shorter: within a build the server is busy, but a long link or custom step can leave it idle for a while; if it exits, the next `cl.exe` spawns a new one.
- A server that already runs on the default endpoint (for example from the Visual Studio IDE) is reused by `cl.exe` and keeps its own setting; the variable only affects a server the build starts.

## Tests

- Source test `aiversebuild_windows_build_is_parallel` (`tests/tests_services_build.inc`) now also checks that `buildWindows` and `build.bat` set `_MSPDBSRV_=-shutdowntime 30`.
- Restart after an idle exit: `_MSPDBSRV_=-shutdowntime 5`, `cl /c /Zi`, 10 s idle (server gone), `cl /c /Zi` again: exit code 0 both times, the second compile started a new server (new process id), which exited again after 10 s.
- Fork CI, Linux x64 gcc, `aiverse_tests` (includes the source test): passed, https://github.com/VirtualMaestro/AIVERSE/actions/runs/48657556398
- `cl /c /Zi` of a one-line file: with no variable `mspdbsrv.exe` exited after about 10 minutes (600 s default, 10 s polling); with `_MSPDBSRV_=-shutdowntime 5` it exited about 5 s after the compile.
- Cold Debug build of `demos/order-upgrade`, Windows 11, MSVC 2022, `aiversebuild --target windows --config Debug`, no other `mspdbsrv.exe` running before each run:

| aiversebuild | Build | Files | exit | mspdbsrv.exe after aiversebuild exits |
|---|---|---|---|---|
| main 35a95f7cf8 | 8.2 min | 938 | 0 | 1 process, 290 MB working set, 298 MB private, gone after 556 s |
| this branch | 6.3 min | 938 | 0 | none |

Build times of single cold runs vary; the two numbers are not a speed comparison.

## Not run

`aiverse_tests` on Windows MSVC locally (passed in fork CI on Linux), macOS and Linux (the change is in the Visual Studio path only), the exported `build.bat` on a machine without the compiler found by aiversebuild.

## Next step

Review, then PR to upstream.
