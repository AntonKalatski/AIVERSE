# PULSE standalone client · 2026-12-15

Branch `feature/aiv20261215_pulse_client`, implementation `af6bf51df06e7933ce4dd907442aebfd2e8e55a6`,
plan `9c3164d1b8`. Integrate after recorder `3911f35a86cbd8ea3dfb021f3a783fba6631890c`.
Changed `apps/client/ClientPulse.h`, `apps/client/GameClient.h`, `apps/client/GameClient.cpp`,
`tests/pulse/client.cpp`. Parent owns manifest, CTest registration and combined verification.

## Capture and reproduction

Launch the standalone game client (GameClient) on a local map in its normal content environment.
Use a fresh destination every run. Example with the platform client executable in `$CLIENT`:

```sh
AIVERSE_BACKGROUND=1 AIVERSE_AUDIO=off AIVERSE_EXIT_AFTER_FRAMES=600 \
  AIVERSE_PULSE_CAPTURE="$BUILD_ROOT/session-1.jsonl" AIVERSE_PULSE_GPU=1 \
  "$CLIENT" --map 0 --spectate
```

No capture without a destination. Hosted Studio previews are excluded. On normal shutdown a non-empty
capture is written locally through `platform::writeNewFileDurably` (exclusive new file, existing parent,
no overwrite). No destination or user content is serialized or logged. A crash before shutdown loses the
capture. The default retains the most recent 1801 complete intervals. Optional
`AIVERSE_PULSE_THRESHOLD_MS=33.33` freezes up to 1800 preceding frames, the first non-startup
interval above threshold and up to 300 following frames. Zero disables the trigger. Keep CPU-only
captures for overhead tests. Any GPU timer changes the measurement workload.

- `f` counts host callbacks. `ms` runs from callback entry to the next entry, `body` through the end
  of the current callback including the compute runtime guard. Last incomplete interval is omitted.
  Startup includes menus, map loading and the first map transition. CPU scopes share the legacy
  client stage logger. `sim` includes pre-simulation setup and input. The scopes cover only part of
  the callback; none represents GPU or worker CPU utilization.
- Camera is the primary shaken pose before projection jitter, yaw in orbit radians. Region `map.N`
  is a numeric map slot. Situations include playback, paused, pending background types and multiple
  ticks. The final advanced local tick supplies up to 64 inspected events, names only, eight distinct
  labels total. Earlier ticks within one callback are unobserved, and network event payloads are
  ignored. ECS state, commands, saves and compute policy are unchanged.
- `AIVERSE_PULSE_GPU=1` requests tagged Metal command-buffer elapsed time through the shared
  `GpuTimingRouter`, at most eight outstanding requests. No raw device drain or waits. Missing,
  invalid and late results stay absent. Other backends keep existing single-query consumers.
- GPU-TWIN: exempt — bounded diagnostic control, clock sampling and trace I/O only.

## Checks

Mac, clean implementation commit above, recorder worktree tip `f338ae86e638ff17cb23cedbe6dfb203e8463a87`.
With TMPDIR and CLANG_MODULE_CACHE_PATH on the designated external build volume:

```sh
c++ -std=c++20 -Wall -Wextra -Werror -DNDEBUG -O2 \
  -ffile-prefix-map="$CLIENT_WT"=. -ffile-prefix-map="$RECORDER_WT"=. \
  -I. -I"$RECORDER_WT" tests/pulse/client.cpp -o "$BUILD_ROOT/pulse50-client-dev/check"
(cd "$BUILD_ROOT/pulse50-client-dev" && ./check)
```

PASS. Cases include malformed threshold, missing serial, startup exclusion, interval versus body,
camera/context, out-of-order synthetic GPU completions and independent subscriber delivery, incomplete
last interval and exclusive creation. Two intentional invalid-threshold notices. `git diff --cached --check`
clean. Before commit the same implementation also passed `GameClient.cpp` compiler syntax checking
using the client's generated compile command with source root redirected to this checkout, object output
and `-c` removed, `-fsyntax-only -I"$RECORDER_WT"` added.

NOT RUN on this branch: complete client link/launch, hardware GPU, platform matrix, CI or merged-tree
Mac quick gate. Next: parent integrates recorder before client, builds the target and checks a real local
capture through the analysis CLI, including GPU coverage on Metal when requested.
