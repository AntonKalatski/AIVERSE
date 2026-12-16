# MARKUP entity trace

Owner studio. Branch feature/aiv202612161_markup_trace, base 5e16bb08056b090641b4e183bd44704665a82990.
Initial scope in docs/features/markup-entity-trace.json. Roadmap in docs/devlog/systems.json,
dependency in docs/agents/feature-policy.json. Extend the existing on-demand local replay export
with bounded, generationally matched command references and a snapshot of the event buffer.
Keep the replay encoding, world state and remote sharing policy unchanged. No inferred causes.
NOT RUN on changed code. Next step is to verify the marked tick against real Simulation and Replay,
including a later edit, missed picks, recycled indices, redaction and bounded output.

## Planning checkpoint
Commit 7235ccfcb0954331faf3029a41c509541ac0613e adds the four records named above.
`python3 -B tools/agents/check_feature.py docs/features/markup-entity-trace.json` reported 0 errors.
The baseline fixture `tests/markup/markup_repro.cpp` first failed to link without JsonCompose and Fixed.
Mac arm64 focused baseline passed using `clang++ -std=c++20 -Wall -Wextra -Werror -I. -Iengine -Ithird_party -DNDEBUG tests/markup/markup_repro.cpp engine/sim/Simulation.cpp engine/sim/Replay.cpp engine/data/Json.cpp engine/data/JsonCompose.cpp engine/core/Fixed.cpp -o "$BUILD_ROOT/aiv202612161_markup_trace/markup_repro"` and running that binary (compiler path remapping enabled).
No code change yet. CI and full Mac quick NOT RUN. Next implement the additive manifest trace.

## Local entity trace

Branch feature/aiv202612161_markup_trace. Code d6360821a080ad2fcaef303362889c42b7dd63d8.
The existing **Save bundle** → **Include repro** path in `apps/client/MarkupDebugHost.h`
resolves the last stroke with the existing picker. `engine/markup/MarkupRepro.h` snapshots
the last 64 event references and exports at most 24 matching commands from the last 4096
in replay order. The new `entityTrace` in the local repro manifest records generation,
selection source, scrubbed LivePatch identifiers and skipped counts. Its command and event
references cannot prove causality. No changes to remote feedback, replay encoding, world
state, input mappings or save files. GPU-TWIN: exempt — bounded diagnostic export on explicit
local save. Further paths are `docs/markup.md`, `skills/workflow/aiverse-markup-bridge/SKILL.md`,
`tests/markup/markup_repro.cpp` and `docs/features/markup-entity-trace.json`.

A first host syntax check found the picker unavailable without the bridge. Moved its guard
to keep the same picker available for local saves. Mac arm64 focused verification on clean
code using `python3 -B tools/agents/evidence.py --id markup-entity-trace-mac -- bash -ec …`
passed. Exact compiler commands in `docs/evidence/markup-entity-trace-mac.json` with
`b=$BUILD_ROOT/aiv202612161_markup_trace`. Output in `docs/evidence/markup-entity-trace-mac.log.txt`.
Both numeric modes of markup_repro passed with real Simulation, Replay encode/decode,
actual LivePatch writes, stale generation and post-capture exclusions, label scrubbing,
event and command bounds. Clang -fsyntax-only passed for the standalone host with and
without bridge defines and for Release with MARKUP enabled. No client link or graphical run.
`python3 -B tools/skills/catalog.py check` validated 339 skills, the strict skill audit
reported zero issues and `python3 -B tools/layers/check_layers.py` found zero inversions.
`python3 -B tools/agents/audit_compliance.py --base 5e16bb0805 --allow-partial` reported
one manifest and zero errors. CI, full Mac quick, non-Mac targets and device performance
NOT RUN. No push or integration. Next verify actual client save and slot playback, measure
large captures and compare confirmed writes across ticks before inferring any causes.
The .gitattributes entry keeps the evidence log digest stable on CRLF checkouts.

At 3e54c1fb0a54066cba79f6edcf37087a96f03f0f the partial audit passed, but strict readiness
found that the LF policy in .gitattributes landed after the tested commit, invalidating
evidence freshness. It also reported the expected untested platforms and performance.
Apply the LF rule to this feature's reports before recording fresh evidence.

## Fresh evidence

At 55987851fd705667a07d40f0a431cc8a22e554b9, reran the same clean Mac arm64 command
with evidence ID markup-entity-trace-verified. Both numeric modes and all three host
syntax checks passed. Exact argv and output are in docs/evidence/markup-entity-trace-verified.json
and docs/evidence/markup-entity-trace-verified.log.txt. The feature manifest now points to this
fresh report. Only .gitattributes and record paths changed since the implementation.
Interactive platform and performance checks remain open, followed by the merged-tree Mac gate.
