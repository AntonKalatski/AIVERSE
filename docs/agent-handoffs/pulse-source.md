# PULSE 5.0.0 source attribution

2026-12-15 · implementation `cda70cac79d936c4c6e1fd806904d0edc2279ff3`
on `codex/pulse-source-420` from `cfd89a69d9`. Branch name predates the 5.0.0
target correction. Integrate with the 5.0.0 development branch only.

## Measurements

- `engine/pulse/SourceScopes.h`, `apps/client/GameClient.cpp` and
  `apps/client/ClientPulse.h` bind one owner-thread observer only during an active
  standalone PULSE frame. No clocks are read by this observer outside capture.
  Inclusive elapsed milliseconds aggregate repeated calls per frame and overlap
  host scopes and each other. Do not sum parent and child scopes.
- `engine/sim/Simulation.cpp` measures runSystem including optional access audit.
  Subsequent world flush belongs to the existing simulation profiler. Four largest
  totals from at most 96 distinct registrations by name. Public engine names become
  `ecs.NAME`. Other names of 1–256 bytes become `ecs.id.HEX`.
- `engine/pulse/LuaScopes.h`, `engine/game/Script.cpp`, `engine/game/ScriptEngine.cpp`,
  `engine/ui/UiLua.cpp`, `apps/client/ClientScript.cpp` and `engine/assets/ui/lib/meta.lua`
  observe protected sim and view calls, standard Lua mechanics, UI cross-state calls,
  asynchronous client callbacks and ordinary non-yieldable game.on events. Preserve the
  instruction hook. Ignore inline chunks, C functions, top-level loads, calls lacking a
  spare VM stack slot and calls outside the observed frame. Three largest totals from
  64 distinct functions. A label `lua.VM.HEX.LN` uses VM sim, view or ui and the positive
  declaration line N. The line locates an entry point, not the slowest instruction.
  Nested pure Lua calls contribute to the observed outer callback.
- HEX is lowercase, zero-padded 16-digit FNV-1a 64 from engine/core/HashPrimitives.h,
  over the exact registered name or the file-backed chunk name after @. Only relative
  Lua names up to 256 bytes with forward slashes are considered. Game chunks are
  project-relative, engine/game/lua files use std and engine/assets/ui uses engine/ui.
  Matching file and line pairs within a VM merge. IDs can collide and are hints only.
- Existing host loader timings aggregate per type as `resource.type.N` across preparation,
  loading and transitions. Two largest totals among 32 types. Resolve N from the same
  build's rules. The shared budget is 2048 observations per frame. Saturation adds
  `source_limit` if an event slot is free. The integrator owns the larger frame scope
  capacity and CTest registration.
- GPU-TWIN: exempt — bounded host timing and trace formatting. No ECS state,
  scheduler, persistence or InputFlow changes.

## Checks

On Mac with temporary outputs and modules on the configured build volume, reused
the compatible PULSE build's Simulation.cpp compile options, newly compiled that object,
and linked with cached aiverse_engine and aiverse_lua. Ran `tests/pulse/source.cpp`,
`tests/simulation_profile_test.cpp` and `tests/pulse/client.cpp` successfully. The client
fixture emitted two expected invalid-threshold notices. The source fixture ran from
the source root with real simulation and Lua, including the shipped UI event dispatcher.
It checks checksum neutrality, independent profile windows, unmodified Lua count hooks,
resource aggregation, privacy and bounded output. All six modified C++ translation units
passed separate syntax-only checks with their own cached compilation flags. Staged
diff whitespace and private-path review clean. No full client link, hardware capture,
merged-tree gate or push. Next integrate the recorder capacity change, run the focused
CTests and inspect an actual capture. Add a local source hint resolver for agent use.

## Local source resolver

Stage `a577dded9339dbd472702211a041166f2c6633ca` adds `tools/pulse/resolve.py`
and `tests/pulse/test_resolve.py` on the same 5.0.0 development branch.

```sh
python3 -B tools/pulse/resolve.py ecs.movement lua.sim.ce99e529bcd707f3.L26 resource.type.0 \
  --project demos/client-command-controls --engine .
```

Local CLI only. The caller selects the game root and optionally the matching engine
checkout. The command never loads a script, imports a game module, follows a manifest
path or constructs a path from a diagnostic label. The source walk skips links, hidden
folders, third-party and build trees. Per root it limits traversal to 32,768 entries,
16 levels and 64 MiB of file reads. JSON documents are limited to 4 MiB each, individual
source files to 2 MiB. At most 32 labels and 8 candidates per label. Inspect `limited`
and the relative paths in `candidates`. A missing candidate is unknown. Refused input
exits 2 with a generic diagnostic.

Literal C++ registration matches are search hints, including possible matches in
comments or inactive code. Dynamic names may be absent. Lua hints compare the chunk
identifier and line range without validating the function or the project revision.
`resource.type.N` and `type.N` refer to insertion order in a direct rules.json types
object. Alternate rules paths, includes, designs, abstract or inherited type definitions
stay unresolved. Confirm revisions and active rule overrides separately.

Mac checks with test scratch space on the configured build volume passed. All four
unit tests succeeded twice with bytecode cache disabled. The example above returned
engine/game/GameCore.cpp line 141, engine/game/lua/waves.lua line 26 and rules.json
line 9 relative to the demo. No truncation. Staged whitespace and path checks clean.
Next register the Python test in CMake, document the local command and run integration
on the 5.0.0 development branch. No merge to main or publication.

## Repeated callback measurements

Stage `ad2198309b66d2d38e223df356fe4fa3c1320293` updates `tools/pulse/overhead.py`
and adds `tests/pulse/test_overhead.py` for the same 5.0.0 branch.

```sh
python3 -I -B tools/pulse/overhead.py --client "$CLIENT" --project "$PROJECT" \
  --bounds 9 9 44 40 --duration 300 --series 3 --out "$BUILD_ROOT/overhead-repeats"
```

Select a trusted standalone client, game, suitable bounds and fresh directory. On Mac,
`--series` accepts 1–12 ABBA blocks, default 1. The schema-1 report keeps the flat runs,
paired B−A and same-setting repeat arrays in block order. Each run uses the median of
120-frame macOS callback means after the first window. The fixed route can end with
stationary frames. These are elapsed callback intervals, excluding platform work,
late GPU completion and shutdown export. No inference about total game cost.

Use summary.medianPairedDeltaMs with pairedMadMs, paired min/max and medianAbsRepeatDeltaMs.
The descriptive heuristic flags fewer than three complete blocks as insufficient_repeats.
To report consistent_direction, all pairs must share a nonzero sign and the absolute
median must exceed the median absolute deviation, median absolute repeat difference
and trace precision of 0.001 ms. Otherwise status is noisy. Even consistent direction
does not establish causality. Both settings receive the same seed and flight. Only the
B runs expose an actual recording. Validate their frame sequence, recorded poses,
ticks, events and quality against the first B run. Check the client, game.json and
capture digests again before publication. A runs remain requestedOnly. A failed
client, missing windows, broken capture, route mismatch or digest mismatch yields an
incomplete.json progress marker without an overhead.json or partial summary.

Mac, isolated Python, output and scratch on the configured build volume. Initial
test invocation could not import the sibling test fixture with -I. After explicitly
adding the fixture directory, `python3 -I -B tests/pulse/test_overhead.py -v`
passed all four tests with simulated child launches and real capture validation.
Staged whitespace and privacy review clean. No actual callback cost measured by this
agent. Next run the command above on the integrated Mac client and record status and
spread in integration evidence. No main update or push.

## One-command local diagnosis

Stage `164791863d15d95d691e5a52631048b16da49dc9` adds `tools/pulse/diagnose.py`
and `tests/pulse/test_diagnose.py`. Use the 5.0.0 integration analyzer with source
diagnostics and owner-thread CPU timing. No changes to the shared analyzer.

```sh
python3 -I -B tools/pulse/diagnose.py --capture "$TRACE" --project "$PROJECT" --engine . --fps 60
```

Select `--frame N` to override the worst non-startup interval. The engine root is
optional. Input is a single explicit regular file of up to 16 MiB and 32,768 lines.
The JSON result identifies the captured bytes and reports location, events, scope and
GPU measurements, resource activity and peer sample counts. stageIncreases and
sourceIncreases rank positive changes from in-budget peers in the same camera bucket
and document context. Missing labels have no inferred zero baseline. Intervals can
overlap. Time outside the callback and time off the owner CPU are distinct observations.
Neither identifies a wait reason. Source matches remain candidates.

Source lookup runs only with a unique captured region and both document IDs.
A canonical map.N selects the map entry of the chosen game's manifest. Check
game.json and the project-owned map JSON under maps/ against their original FNV-1a
fingerprints. Reject traversal and symlink components and check identities again
after source lookup. Unknown, mixed or mismatched identities retain the local
measurements but yield no source hints. These document IDs do not authenticate
content or establish that a source revision, rule overlay or binary also matches.

Mac, `python3 -I -B tests/pulse/test_diagnose.py -v` passed 5/5 on the configured
build volume with the two current CLI scripts and a temporary copy of analyze.py
from integration revision `9ac56300a5`. Cases cover worst-frame and explicit selection,
source and wait growth, missing comparisons, project and map edits, mixed identities,
unsafe files, entry limits and path-free output. Staged whitespace and privacy review
clean. No game code was launched. Next run the CLI on a real integration recording
and register the Python suite in CTest. No merge to main or publication.

## 2026-12-15 · PULSE 5.0.0 · Offscreen GL / Vulkan timing

Test stage `8b6546f2f898c017f7894f62579b5bf1048504ea` for integration revision
`3341e5372b037c372f8eeeb77b1799d8cbde9d82`. Apply to that integration tree.
The development branch alone predates the isolated-timer argument.

- `tests/pulse/device_timing.h` submits 33 frames, checks a pixel from the
  first 512 × 512 shader draw and reads the real ClientPulse JSONL. Requires 32
  complete intervals, at least four positive GPU observations, matching serials,
  no exported zeros and a clean timing router. Missing measurements are allowed.
  The first GL frame has a competing subscriber, so it must have no GPU row.
  Vulkan uses two subscribers and checks each exported time against its peer.
- `tests/pulse/gl_device.cpp` uses accelerated CGL or surfaceless EGL/GLES3.
  `tests/pulse/vulkan_device.cpp` requests the production device without WSI.
  Both accept `--require-software` and fail closed for an unknown renderer.
  GPU-TWIN: exempt — bounded diagnostic control and trace I/O only.

### Observations

The initial local CGL probe used an unavailable profile constant. Using
`kCGLOGLPVersion_GL4_Core` confirmed accelerated OpenGL 4.1 via Metal, 32 elapsed
bits and zero timestamp bits. At `c3c6c1da20` fast clears yielded 31 zero rows.
Three 512 × 512 draw trials gave 12, 11 and 12 positive values out of 31, with
zeros elsewhere. After the integration fix at `3341e5372b`, three hardware
runs passed with 10, 15 and 11 positive rows respectively and zero exported
zeros. Software-only mode correctly rejected this accelerated renderer.

Mac C++20 syntax checks passed for the Vulkan test and GfxVulkan.cpp. The
existing Android arm64 API 28 toolchain linked the EGL/GLES3 test and syntax
checked the Vulkan test. No Android execution. No local Vulkan loader or Linux
runtime was available. No software or Vulkan runtime result claimed. Build
footprint was below 1 MiB on the configured build volume. No baseline assigned.

### Reproduce

From the integration tree with the test applied, use an existing writable
`$BUILD_ROOT` on the configured build volume. Mac hardware check

```sh
c++ -std=c++20 -O1 -DNDEBUG -I. tests/pulse/gl_device.cpp \
  engine/gfx/gl/GfxGL.cpp engine/platform/PluginJson.cpp \
  -framework OpenGL -o "$BUILD_ROOT/gl-smoke"
(cd "$BUILD_ROOT" && ./gl-smoke)
```

Next run both Linux Mesa checks after the integrator registers the targets.
Use a Linux tree configured with `-DAIVERSE_VULKAN=ON -DAIVERSE_SPIRV_OPT=OFF`,
EGL and GLES headers, Mesa software drivers and a Vulkan loader. Set
`$LVP_ICD` to Mesa's installed lavapipe ICD manifest.

```sh
cmake --build "$BUILD_ROOT" --parallel 2 --target aiverse_pulse_gl_device aiverse_pulse_vulkan_device
(cd "$BUILD_ROOT" && EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 \
  GALLIUM_DRIVER=llvmpipe AIVERSE_GLES_GPU_TIMING=1 ./aiverse_pulse_gl_device --require-software)
(cd "$BUILD_ROOT" && VK_ICD_FILENAMES="$LVP_ICD" ./aiverse_pulse_vulkan_device --require-software)
```

No CI or production edits in this stage. No push or merge to main.
