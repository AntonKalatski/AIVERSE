# WGSL pack recording and the WebGPU smoke test work with a relative build folder

Base: main at f9c6428886. Branch `fix/webgpu-tools-relative-dir`, code commit 9f6b6450e6.

## Problem

`tools/webgpu/record_misses.mjs` and `tools/webgpu/smoke.mjs` build each file path as `path.join(dir, url)`, which stays relative when `--dir` is relative, and then require it to start with `path.resolve(dir)`, which is absolute. With a relative `--dir` every request gets 404. `record_misses.mjs` still prints `misses this run: 0` (the page never compiled a program), so `record_pack.sh` with a relative build path looks complete while nothing was recorded.

## Change

Both servers compute `root = path.resolve(dir)` and join request paths onto it, so the prefix check compares absolute with absolute. Absolute `--dir` behaves as before.

## Verification

- `record_misses.mjs --dir <relative web build> --seconds 20 --verbose 1` (Windows, Node, Playwright Chromium, web build of main f9c6428886):
  - before: `Failed to load resource: ... 404`, `misses this run: 0`, `settled: unknown`;
  - after: `[loading] first menu frame in 3850.7 ms`, `settled: webgl2`.

## Not run

- `smoke.mjs` (same two lines; needs the webgpu-smoke build).
- macOS, Linux, the Mac quick gate.

## Next step

Review and squash into main.
