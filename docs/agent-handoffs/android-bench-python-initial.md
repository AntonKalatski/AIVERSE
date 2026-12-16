# The Android bench finds a working Python on Windows

Base: main at 5c16a62d29. Branch `fix/android-bench-python`, code commit 0caeb5b5f4.

## Problem

`tools/perf/android-bench.sh` picked its interpreter with `command -v python3 || command -v python`. On Windows (Git Bash) `python3` is often missing, or it is the Microsoft Store alias stub: `command -v` finds it, but it prints "Python was not found" and exits 9009. `fetch_templates.py` then never runs, the template folder is empty and a full-build bench stops with `cannot install the template packages (no /skirmish/game.json)`.

## Change

- `android-bench.sh` probes the interpreter only when it must fetch the templates (full build, no `--project`, `AIVERSE_TEMPLATES_DIR` unset): the first of `$PYTHON`, `python3`, `python`, `py -3` for which a Python 3 check succeeds. If none runs it exits 1 with `android-bench.sh: no working Python 3 (...); set PYTHON or AIVERSE_TEMPLATES_DIR`. Linux and macOS still use `python3` first; a set `AIVERSE_TEMPLATES_DIR` still needs no Python.
- New CTest `perf_android_bench_python` (Python driver, exit 77 = skip): runs the bench with stub `python3` (exits 9009) and `py` (exits 9009), default project and full build. Case 1: `python` stub works, logs its arguments and prints a folder without `skirmish/game.json`; `fetch_templates.py` must run through it and the script must stop at the template check, before adb or any build. Case 2: no interpreter runs; the bench must fail with the clear message. On Windows the driver uses Git Bash next to `git` when `bash` on PATH is the WSL launcher; it skips if no bash can see the repository.

## Verification

- `tests/perf/android_bench_python_test.py` run directly on Windows 11 with Git Bash: on main both cases fail (no `fetch_templates.py` call, no clear message); on this branch it prints `android-bench python: ok`.
- `bash -n tools/perf/android-bench.sh`: ok.
- In Git Bash, `$(python -c "print(1)")` with a native Windows Python has no trailing carriage return, so the template path is used as printed.

## Not run

- The test through `ctest` in a configured tree.
- A full bench with a real `fetch_templates.py` download, build and device.
- Linux, macOS, the Mac quick gate.

## Next step

Review and squash into main.
