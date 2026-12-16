# The WGSL pack recorder finds a working Python on Windows

Base: main at ce41a1817b. Branch `fix/webgpu-record-pack-python`, code commit 12a6722782.

## Problem

`tools/webgpu/record_pack.sh` (docs/webgpu.md, W3) runs `wgsl_corpus.py` and `wgsl_pack.py` with `python3`. On Windows (Git Bash) `python3` is often missing, or it is the Microsoft Store alias stub, which prints "Python was not found" and exits 9009. The corpus step then fails silently (`|| true`) and the pack step fails, so no `shaders.wgslpack` is written.

## Change

- `record_pack.sh` picks the interpreter once, before the recording loop: the first of `$PYTHON`, `python3`, `python`, `py -3` for which `-c ''` succeeds. If none runs it exits 1 with `record_pack.sh: no working Python 3 (...); set PYTHON`. Linux and macOS still use `python3` first.
- New CTest `webgpu_record_pack_python` (Python driver, exit 77 = skip): runs the script with stub `node` (reports 0 misses), `python3` (exits 9009) and `py` (exits 9009). Case 1: `python` stub works and logs its arguments; both scripts must run through it and the recorder must exit 0. Case 2: no interpreter runs; the recorder must fail with the clear message. On Windows the driver uses Git Bash next to `git` when `bash` on PATH is the WSL launcher; it skips if no bash can see the repository.

## Verification

- `tests/web/webgpu_record_pack_python_test.py` run directly on Windows 11 with Git Bash: on main both cases fail (non-zero exit from the stub, 49 in Git Bash; no clear message); on this branch it prints `webgpu record_pack python: ok`.
- `bash -n tools/webgpu/record_pack.sh`: ok.
- The fixed script in Git Bash with only `node` stubbed (0 misses) and real interpreters: with a working `python` it picks `python`; with `python3` and `python` hidden behind 9009 stubs it picks `py -3`. In both runs `wgsl_corpus.py` and `wgsl_pack.py` start and fail only on the empty corpus (`no programs in corpus`, no `report.json`), so the paths reach the Windows interpreter correctly.

## Not run

- The test through `ctest` in a configured tree.
- `record_pack.sh` end to end with a browser and Tint.
- Linux, macOS, the Mac quick gate.

## Next step

Review and squash into main.
