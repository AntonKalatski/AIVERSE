# PULSE recorder · 2026-12-15

Branch `feature/aiv20261215_pulse_recorder`, plan `9c3164d1b844985aee2a52ec9ee1e3e9ddc652d6`,
implementation and tested SHA `3911f35a86cbd8ea3dfb021f3a783fba6631890c`.
Paths `engine/pulse/Recorder.h` and `tests/pulse/recorder.cpp`. Parent owns the
shared manifest, CMake, engine tiers, skill, integration checks and roadmap.

The new host-owned C++20 API retains a bounded window around the first manual
or threshold trigger. A manual stop freezes a partial window. No heap activity
is needed for recording after start. Identifiers accept 1–63 ASCII letters,
digits, dots, underscores or hyphens. The host checks addEvent and addScope
for rejected labels or exhaustion (8 unique events and 16 distinct scopes).
The host must keep device timing subscriptions scoped to the current session.
recordGpu accepts completed, valid whole-frame milliseconds only, keyed by
unique increasing frame serials. Late arrivals after stop may fill retained
frames before JSONL export. No new GPU queries, simulation, save, input or
network changes. GPU-TWIN: exempt — bounded owner-thread diagnostic control and trace I/O.

Ran from the clean SHA on macOS, with temporary and cache directories on the designated build volume:

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -pedantic -DNDEBUG -O2 -I. -ffile-prefix-map="$recroot"=. tests/pulse/recorder.cpp -o "$BUILD_ROOT/recorder"
"$BUILD_ROOT/recorder"
"$BUILD_ROOT/recorder" --emit | python3 -B -c 'import json,sys; rows=list(map(json.loads,sys.stdin)); assert len(rows)==4 and rows[2]["trigger"]=="threshold" and rows[2]["ctx"]["region"]=="river" and rows[2]["ctx"]["events"]==["rain"]; print(rows[2])'
"$BUILD_ROOT/recorder" --bench
clang++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. -O1 -fsanitize=address,undefined -ffile-prefix-map="$recroot"=. tests/pulse/recorder.cpp -o "$BUILD_ROOT/recorder-san"
"$BUILD_ROOT/recorder-san"
```

All commands exited 0. Release and sanitizer cases covered wrap, frozen
tail, startup exclusion, manual trigger, malformed inputs, unknown fields,
bounded labels, stale and late GPU samples, output errors and re-arming.
500,000 synthetic host frames with one event and two scopes yielded 78.94 ns
mean construction and recording time in one Release run. Ring payload was
2,248,272 bytes (900 + 1 + 300 slots). Timing excludes device queries, game
instrumentation and export, so whole-game overhead remains unmeasured.

CI, merged-tree Mac quick gate, hosted client, real GPU, other platforms,
Studio and MCP NOT RUN in this branch. Next integrate the recorder with the
client, register CTest and check the emitted fixture against the analyzer.
Keep the work scoped to PULSE 5.0.0, with no release tag or publication here.
