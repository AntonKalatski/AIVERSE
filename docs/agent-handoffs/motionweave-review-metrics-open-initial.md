# The MotionWeave locomotion review tool checks that metrics.json opened

Base: main at 466bbd7bf0. Branch `fix/motionweave-review-fopen`, code commit 7a8332c678 (`tools/animation/motionweave_locomotion_review.cpp`).

## Problem

`aiverse_motionweave_locomotion_review` (`tools/animation/motionweave_locomotion_review.cpp:249`) opens `<dir>/metrics.json` with `std::fopen` and does not check the result. If the file cannot be created (for example `<dir>/metrics.json` is a directory, or `<dir>` is read-only), the null `FILE*` goes to `std::fprintf` and `std::fclose`: undefined behavior, in practice a crash.

## Change

The path is kept in a local; if `fopen` fails, the tool prints `<path>: cannot open for writing` to stderr (the tool's existing `"%s: %s\n"` error style) and returns 1.

## Tests

- No regression test: the tool has no CTest entry or test harness. It is built only with `AIVERSE_BUILD_TOOLS` on desktop and is run by hand (see `docs/motionweave.md`).
- Fork CI, build of `aiverse_motionweave_locomotion_review` plus `motionweave_phase_seed`: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48185748324 — success on Linux x64 gcc and Windows MinGW (the tool compiles and links on both).
- The tool was not run before or after the change.

## Not run

Windows MSVC, macOS, a run of the tool with an unwritable output path.

## Next step

Review, then PR to upstream.
