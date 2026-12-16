# PULSE memory, loading and frame boundaries

2026-12-15 · branch `feature/aiv20261215_pulse_client` · implementation
`032797f9488bd0e8ac25858d6ff9de2e112b4d3c` · integration plan in
`docs/agent-handoffs/pulse-integration.md`.

## Capture contract

- `apps/client/main.cpp`, `apps/client/GameClient.h`, `apps/client/GameClient.cpp` and
  `apps/client/ClientPulse.h` use the existing standalone opt-in and platform callback.
  When that boundary exists, `ctx.pacing.endFrameMs` runs from the client callback exit
  through device endFrame, including any intervening host work. `nextFrameMs` covers the
  remaining interval to the next client callback, including scheduling, input and beginFrame.
  Neither interval isolates vsync or a GPU wait. Both are portions of the same wall interval.
- At most every 500 ms during active gameplay presentation, `ctx.memory` reuses
  `platform::memoryVitals()` with the platform's own meaning in bytes. Apple reports physical
  footprint, Windows working set, Linux and Android RSS, Web wasm heap capacity. Available
  memory is OS-specific. Missing measurements are omitted. Texture and buffer values are
  lower bounds for the renderer's live allocations with known sizes. Unknown sizes have
  separate counts. No GPU readback, additional resource walk or synchronization.
- `apps/client/ClientLoading.cpp` records queue sizes, cumulative local readiness stalls and
  the model texture cache's GPU texture count under `ctx.streaming`. `ctx.resources` holds
  up to four type associations per frame, ranked by blocking transition and then host
  duration. `type.N` refers to rules table index N in that build. Repeated retained pairs
  accumulate counts and time. `type_prepare` includes calls that did not finish preparing.
  `type_load` includes the optional asset loader. `type_wait` records the transition to
  map loading only. Subsequent work belongs to its own loading frames. No filenames or paths.
  Nested scopes `stream.background`, `stream.world`, `stream.wait` and `pulse.sample`
  overlap their host stages. Never add child costs to parent durations.
- `engine/pulse/Observations.h` and `engine/pulse/Recorder.h` keep session history across
  ring eviction without moving the trigger or changing the window. Export attaches summaries
  to the last non-startup frame if retained. `memoryHistory` reports the first, last and
  highest observed process samples. `frameHistory` compares nearest-rank P95 of the first
  and last 120 completed non-startup intervals once 240 are present. Times are frame start
  seconds. Sampling may miss short peaks. History ends at recorder stop.
- GPU-TWIN: exempt — bounded host diagnostics, clock sampling and trace I/O. No authoritative
  simulation, input, gameplay persistence or renderer policy changes.

## Verification status

No build, syntax check, tests or client run for this change before main, as requested by the user.
Added cases in `tests/pulse/client.cpp`, `tests/pulse/recorder.cpp` and `tests/pulse/route.cpp`
for callback boundaries, sample cadence, unavailable readings, bounded resources, ring eviction,
summary reset and route isolation. Reviewed changes for private paths before committing.

Next, the integrator should run these targets on main with the analysis and route tests, then
capture the real standalone client and inspect timestamps, OS memory labels, queue counters,
dependency associations when loading occurs and history on a long run. Record post-merge
evidence and the Mac gate separately. No push from this branch.
