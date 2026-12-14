# Tests: device_telemetry and voice_core run clean under AddressSanitizer and ThreadSanitizer

Base: main at 6f519a770c. Branch `fix/tests-clean-under-asan`, code commits 5e8bf2fbf4 (first version), 4768730ed9 (device_telemetry: the crash child starts from the default SIGSEGV action instead of an ASan-only hook) and 8453c8eace (voice_core links and runs under ThreadSanitizer).

## Problem

Fork verify run with `sanitize=address` (Linux clang, https://github.com/VirtualMaestro/AIVERSE/actions/runs/49121299286) failed two tests that pass without ASan. A full ThreadSanitizer run (Linux clang, https://github.com/VirtualMaestro/AIVERSE/actions/runs/49141930374) failed to link `aiverse_voice_tests`.

### device_telemetry (`aiverse_device_telemetry_test`)

`realCrashInChild` forks a child that calls `platform::installCrashCapture` and writes through a null pointer. The parent expects the child to die from SIGSEGV and leave a crash file. Under ASan:

```
==ERROR: AddressSanitizer: SEGV on unknown address 0x000000000000 ... #0 crashHere tests/services/DeviceTelemetry.cpp:235
tests/services/DeviceTelemetry.cpp:248: CHECK failed: WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV
```

Cause: sanitizers install their own SIGSEGV handler at start-up. `installCrashCapture` (`engine/platform/CrashCapture.cpp`) saves the previous handlers and its `onSignal` writes the record, then restores and calls the previous `SA_SIGINFO` handler. Under ASan that handler is ASan's, which reports and exits (with CI's `abort_on_error=1`, via abort) instead of the default action killing the child with SIGSEGV. ThreadSanitizer installs a SIGSEGV handler too, so the same chain applies there.

### voice_core (`aiverse_voice_tests`) under ASan

The test replaces `operator new(std::size_t)` (counting, `malloc`) and `operator delete` (`free`). `std::stable_sort` in `NetSim::deliver` takes its buffer from `operator new(std::size_t, const std::nothrow_t&)`, which was not replaced. Under ASan that is ASan's allocator, and the buffer goes back through the replaced delete to `free`:

```
ERROR: AddressSanitizer: alloc-dealloc-mismatch (operator new vs free)
```

### voice_core (`aiverse_voice_tests`) under ThreadSanitizer

The link fails with "multiple definition of `operator new(unsigned long)`" against `libclang_rt.tsan_cxx`: TSan's static runtime defines `operator new`/`operator delete` itself, so the test's replacements cannot link.

## Change

- `tests/services/DeviceTelemetry.cpp`: the forked crash child calls `std::signal(SIGSEGV, SIG_DFL)` before `platform::installCrashCapture`. The capture then saves the default action as the previous handler and chains to it, so the child dies from SIGSEGV under any sanitizer (ASan, TSan) as it does without one. Only the child changes; the parent's checks and the terminate case (SIGABRT) are unchanged. The first version (5e8bf2fbf4) used an ASan-only start-up hook in this file instead; 4768730ed9 removed it, because it covered ASan only.
- `tests/voice/voice_core_test.cpp`: also replace the nothrow `operator new` (forwarding to the counted `operator new`, which is what its default does, so the allocation budget counts the same allocations) and the nothrow `operator delete` (`free`). Array forms are left alone: under ASan both `new[]` and `delete[]` are ASan's; without ASan their defaults forward to the replaced scalar forms.
- `tests/voice/voice_core_test.cpp` under ThreadSanitizer (`__SANITIZE_THREAD__` for gcc, `__has_feature(thread_sanitizer)` for clang): the test does not replace `operator new`/`operator delete`, skips the allocation check (prints `budget: allocation check not run (ThreadSanitizer owns operator new)`) and skips the time bounds (reason `ThreadSanitizer build`). Without TSan the budget checks are unchanged.

Engine code is unchanged.

## Verification

- Windows MSVC Release, first version 5e8bf2fbf4, targets `aiverse_voice_tests` and `aiverse_device_telemetry_test`: `ctest -C Release -R "^(voice_core|device_telemetry)$"` passed 2 of 2. `voice_core` printed `budget: ... 0.00 allocs/frame; ... 0.00 allocs/frame; 550 frames` and `all checks passed`; `device_telemetry` printed `device telemetry: OK`. The POSIX crash part and the sanitizer blocks are not compiled on Windows. 4768730ed9 and 8453c8eace change only POSIX-only or ThreadSanitizer-only code, so this run was not repeated.
- First version 5e8bf2fbf4 (history): fork verify run https://github.com/VirtualMaestro/AIVERSE/actions/runs/49143332041 (sanitize=address, ASan+UBSan), Linux clang and gcc: `device_telemetry` and `voice_core` pass on both. This run predates 4768730ed9 and 8453c8eace.
- Before 8453c8eace: the full ThreadSanitizer run 49141930374 (Linux clang) fails to link `aiverse_voice_tests` with the error above.
- Current branch, ASan: fork verify https://github.com/VirtualMaestro/AIVERSE/actions/runs/49151891419 (sanitize=address), Linux clang and gcc: `device_telemetry` and `voice_core` pass.
- Current branch, ThreadSanitizer: fork verify https://github.com/VirtualMaestro/AIVERSE/actions/runs/49151894222 (sanitize=thread), Linux clang and gcc: `device_telemetry` and `voice_core` pass.
- ThreadSanitizer baseline on main: fork verify https://github.com/VirtualMaestro/AIVERSE/actions/runs/49151682691 (sanitize=thread, same two tests on main 6f519a770c): failure.

## Known, not fixed here

- A full ASan run stays red because of `modeling_texture_bake`: UBSan (`-fsanitize=function`) reports inside third_party xatlas. This PR does not change it.

## Not run

- macOS and the Mac quick gate.

## Next step

Review and squash into main (PR #568).
