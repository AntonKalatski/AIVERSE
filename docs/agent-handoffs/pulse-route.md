# PULSE primary-view route · 2026-12-15

Branch `feature/aiv20261215_pulse_client`, implementation `57cff6c6a473902bea2f5691081b20cba2a0ec3c`,
base `35d0366880df7b9d89c6d1e48e0769d6e267ed18`.
Changed apps/client/{ClientPulse.h,ClientPulseRoute.h,GameClient.cpp}, engine/pulse/Recorder.h and
tests/pulse/{client,route}.cpp. Integration owns CMake, software guide, skill, policy, manifest and real client runs.

## Contract

New client captures carry version 1 `ctx.pose` for standard perspective and orthographic orbit cameras.
It covers target XYZ, orbit distance, pitch/yaw/FOV in radians, orthographic mode, clipping planes,
orthographic half-height override, design aspect ratio, lens shift and render dimensions. Asymmetric,
oblique, already-jittered, direct quaternion and invalid projections have no replayable pose.
`ctx.shadows` and `ctx.postfx` are integer quality settings observed at the main renderer before submission
(0 off, 1 low, 2 medium, 3 high). They do not measure actual individual passes.

Example from a fresh local capture with `AIVERSE_CAM_FLY` or normal camera navigation. Clear
`AIVERSE_CAM_FLY` for replay and keep the same map, backend and configuration.

```sh
AIVERSE_BACKGROUND=1 AIVERSE_AUDIO=off AIVERSE_PULSE_ROUTE="$BUILD_ROOT/source.jsonl" \
  AIVERSE_PULSE_CAPTURE="$BUILD_ROOT/result.jsonl" AIVERSE_PULSE_GPU=1 \
  "$CLIENT" --map 0 --spectate --size 960x540
```

Standalone GameClient parses the selected regular file once using PluginJson. Limits are 16 MiB,
16 KiB per line, 32768 lines and 1801 measured frames. One map slot, strictly increasing source frame
numbers, first_view on the first measured frame only, complete orbit poses and matching render sizes
are required. Startup rows do not advance the playback cursor. At each measured camera submission, the
stored post-shake pose replaces only the local view before PRISMA jitter. The actual pose is captured
again, with `ctx.routeFrame` equal to the original `f`. The following callback must close each interval
and the recorder must accept the identical pose. Replay forces the stall threshold off. The last such
callback requests exit. Rejection, collision with a fly-through or incomplete playback leaves no fresh
output. Check the result file and its ordered route links rather than relying on process exit status.

This is view reproduction only. Simulation state, tick timing, controller camera, UI, asset streaming,
camera volumes, temporal histories and cache state remain independent. Check comparable workload and
quality separately before attributing a performance change. No InputFlow mapping, simulation mutation,
game command, save or replay-format change. GPU-TWIN: exempt — bounded diagnostic control and trace I/O.

## Validation

Mac arm64, clean implementation SHA above. All outputs, temporary files and compiler cache under the
external build root. A shell parse error in the first bundled rerun prevented execution. Corrected
the heredoc terminator and reran all checks. Equivalent commands, with `$WT` the checkout:

```sh
for test in route client recorder; do
  extra=""
  if [ "$test" = route ]; then extra=engine/platform/PluginJson.cpp; fi
  c++ -std=c++20 -Wall -Wextra -Werror -DNDEBUG -O2 -ffile-prefix-map="$WT"=. \
    -I. "tests/pulse/$test.cpp" $extra -o "$BUILD_ROOT/pulse50-client-dev/$test-test"
  (cd "$BUILD_ROOT/pulse50-client-dev" && "./$test-test")
done
```

PASS all three, including exact round-trip, startup, final interval, GPU isolation, rejected files,
incompatible views and early stop. GameClient.cpp syntax check PASS using the Release compilation
database, substituting this checkout, dropping object output and `-c`, adding `-fsyntax-only`.
`git diff --cached --check` clean. Full game, Metal, CTest, CI, other platforms and Mac merged-tree
quick gate NOT RUN in this branch. Next build the combined client and route test (link
engine/platform/PluginJson.cpp), confirm a real moving capture and deliberate mismatch, then compare
ordered projection and quality evidence with the experiment runner.
