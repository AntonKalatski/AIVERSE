# LIQUA scene authoring · 2026-12-16

Owner LIQUA on claude/project-thread-tf8bqe starting at
1dcf949e7660de5c727569678ae42d95321a73fe. Fetched origin/main
25a0faacfc5449aeab361aedf61a7bbc0989a699, already merged.
The two roadmap entries remain in progress.

F25 adds saved per-volume selection of the existing native surface.
Verify old appearance data, scene selection, undo, redo, malformed
input and save/reopen with the existing Liquids operations.
F26 follows with map ports for the existing NEREID flood resource,
including a real GameCore transfer and replay. No separate solver,
editor transport, new controls or graph data. Recheck both native
hosts and the four manifests. No phone, publishing, CI or full gate.

## F25 · map-selected mesh

Plan 7a45c8aa389f16acb4c9d06c8298a7914d34237f. Implementation
efd51aba4a3db12e792b30a4acb2de0203baef67. See docs/evidence/liqua-authoring-f25.json
and .log.txt. The report checks both CTest logs at that SHA and reruns the
native StudioSession fixture and registry. The original CTest invocation
used the old Studio test object, so the new assertion was compiled again
and its specific PASS row checked separately.

- engine/fluid/LiquaData.h, LiquaEcs.h and LiquaInstall.h add render.surface
  and liqua.look v3 with v1/v2 migration. engine/view/game/GameLiquids.cpp
  uses the selected tank unless an explicit boolean or 0/1 environment
  override is supplied. The particle solver hash stays the same. The
  serialized appearance schema changes, so use matching builds for peers.
- apps/editor/core/LiquaOps.cpp extends the Liquids panel operations.
  apps/studio-native/tests/StudioLiquaTests.cpp and tests/liqua_mcp.py
  cover inspection, failure before mutation, history, save, reopen and
  identical solver hash. No new tool names or graph-owned fields.
- tests/fluid/liqua_data_test.cpp and tests/fluid/liqua_game_view_test.cpp
  verify migrations and selection. docs/liqua.md and
  skills/world/aiverse-liqua/SKILL.md document the authored setting.
- Rebuilt aiversemcp and aiverse_studio_liqua_session_tests. The stale
  server had 718 tools and missed unrelated families. The rebuilt server
  passed tools/list and mcp_registry, 726 tools. Ran ./run-tests.sh
  --no-build --build-dir "$L/mac" twice with --filter
  "^(liqua_data|liqua_game_view)$" and "^(liqua_mcp|studio_liqua_session)$".
  All passed. Used the same Debug tree for aiverse_client and map 0 of
  a scratch copy of demos/liqua-pools. Set render.surface to mesh on
  volume 0 and unset AIVERSE_LIQUA_MESH. Repeated the F23 frame 75
  settings. The Metal capture matched every channel at threshold zero.
- No GUI interaction, Studio window capture, full gate, CI or publishing.
  Next add F26 and recheck all affected records on the shared tree.

Looked: OBSERVED - The rendered blue fountain, glass and rim match
docs/evidence/liqua-mesh-f23-metal-75.png exactly.

## F26 · initial result

3b969c033ec62e18dbe324c735e7a3ac5838d76f adds bounded map decoding in
engine/fluid/LiquaFloodScene.h, spawning in engine/fluid/LiquaData.h
and live binding in engine/game/GameCore.cpp. The grid belongs to NEREID.
Existing exchange and routing own all updates. An initial catalog check
flagged an exemption marker on a JSON parser. Parsing and setup are
outside the compute catalog under the architecture contract, so corrected
that classification before committing. The 211-entry catalog, layers,
skills and strict skill audit passed. See docs/agents/liqua.md,
docs/liqua.md and skills/world/aiverse-liqua/SKILL.md.

apps/editor/core/LiquaOps.cpp, apps/studio-native/tests/StudioLiquaTests.cpp
and tests/liqua_mcp.py exercise one live surface ID, a dry two-cell grid
and two ports. Registry audit passed at 726 tools. The standalone
liqua_mcp CTest passed in 47.55 s and aiverse_studio_liqua_session_tests
passed with the new flood and mesh checks. tests/fluid/liqua_data_test.cpp
has additional validation checks pending execution.

FAIL in tests/fluid/liqua_gamecore_test.cpp on the first direct
aiverse_liqua_gamecore_tests run. The total stayed constant for six
ticks but the combined routing and return assertion failed. Each step
can route one column cm to the outlet and drain it within the same
tick. Checking the remaining depth misses this case. Next require the
signed flow on the shared edge and a separate release observation,
then repeat save and replay. No CI, full Mac or publication.

## F26 · verified on the live game host

Failure record 0c9effdd414ea625ec04f37be70c23e939b4b693.
Correction ee8e46b6255136dd9cf3e77a8ca09e1cf10f24d6 changes only
tests/fluid/liqua_gamecore_test.cpp. Positive X flow in both cells
records the transfer. The fractional balance on the release port
independently proves successful particle insertion. The delivered
column can drain during the same step. No solver change was required.

See docs/evidence/liqua-authoring-f26.json and .log.txt for commands
and results. Rebuilt affected targets using the existing Mac Debug
tree at $L/mac. The standalone GameCore test passed twice. Starting
with 64 particles at 50 mm rest spacing, the volume across particles,
both links, the grid and the finite store stayed at 8000000 mm³.
On reload all ten further ticks matched. The ordinary map test also
preserved all 20 replay ticks. The authored flood fixture rejected a
missing body and the data test rejected ambiguous or duplicate inputs.

The focused run passed 10/10 CTests in 66.36 seconds without skips.
Both standalone MCP and native StudioSession covered inspection, failed
edit, undo, redo, save, reopen and a nonmutating preview. The independent
MCP test checked the preview ledger. Registry audit passed at 726 tools.
Both flows use the existing Liquids panel and share the volume parser.
No graph owns the map section or participates in its lifecycle.
Seven runner tests, all nine native Metal comparisons, the Compute and
skills catalogs, strict skill audit and layers passed. F26 timings are
Debug diagnostics only. F24 retains its separate optimized workload
report. Browser extraction and classification remain the F23 checks.

Limits include one authored grid, one closed water volume, initial dry
cells, explicit enabled NEREID surface ID and CPU routing. No new GPU
scheduling, live terrain resampling, automatic port placement, or GUI
capture. No CI, full Mac, phone, publication or merge to main. Next
check the manifests and coordinate the profiler catalog with its owner.

## F27 · base API coverage at c5108e05f3033ba392d62726af54817e511674a9

F25 changed the appearance in engine/fluid/LiquaEcs.h. Earlier F13–F22
work changed engine/fluid/Liqua.h and the same ECS header. Update the
base liqua-fluids acceptance record along with the four 5.0 records.
The related roadmap acceptance stays in progress. No release decision.

docs/evidence/liqua-base-f27.json and .log.txt cover the CPU solver,
Metal surfaces, compute_profile and compute_policy. The latter two
are host checks, including a device double. They do not establish full
profiler acceptance. The separate F26 report covers 10 more CTests,
native Metal Compute parity, catalog checks, MCP and Studio. All three
simulation manifests passed check_feature.py --ready together.

Repeated the isolated Chrome WebGPU fixture from F23, with the same
verified binary and unchanged private copy of the pack. Confirmed no
changes since f5cd229d9d to the shared Compute, graphics, LIQUA GPU
headers, four algorithms or device fixtures. All nine result rows
passed again in Chrome over Metal, zero skips or missing shaders.
No new WebGPU render path. The F25 map setting exercises native Metal.

Scope excludes a new Box3D run, other GPU devices, physical phones,
linked GUI capture, production budgets, site publication and merged
Mac acceptance. The compute-profiler owner has independent tuning work.
Carry the catalog changes to that owner for integration. No changes
to its manifest, shared WGSL, CI or integration checkout here.

## F27 · allocation check at 88a861849a6fba455d72d1150dc2f3f83d5e3f01

docs/evidence/liqua-alloc-f27.json includes the complete small benchmark
and command. It compiles the solver header with Clang -O2 -DNDEBUG
-fno-fast-math linked to the Debug engine archive. The closed PBF tank
kept all 1000 particles throughout 10 warmup and 120 measured steps.
The workload is the PBF tank from F24. Median, p95 and worst step times
were 3.273, 13.695 and 58.792 ms for Fixed, and 1.339, 5.179 and
14.350 ms for FloatReal. At 120 steps/s a single step has 8.33 ms.
Both medians fit, but the Fixed p95 and both maxima exceeded that
interval on this shared host. Do not infer a production frame budget.

The main thread issued about 595 ordinary C++ new/new[] calls requesting
about 285 kB per step, in each mode. This is cumulative allocation
traffic. It excludes aligned allocations, direct C allocation and GPU
buffers. Aggregate peak resident set was 25247744 bytes. See the F23
mesh handoff for device stream sizes and GPU sample caveats. For the next
optimization profile the shared SPATIUM neighbour scratch buffers before
changing either solver. No competing grid was added here.

## F28–30 delivery plan

After integrating main 67f600ec70, retain SPATIUM's cell order and GPU contract while
reusing dense neighbour storage in PBF. Measure against F27 and compare every available
SIMD backend. Feed resident water geometry to the existing optical passes and compare
real frames, CPU, Metal and browser fixtures. Check the Compute Profiler's catalogue
dependency separately, preserving its owner's reports. Stage bilingual site sources
locally for the integrator. No release, CI, device slot or full gate here.

## F28 · stable bounded neighbourhoods

Stage 2b23bfe09e68041d275468a30ddbeb8ab61e3195 after merge
b6b9e9e70c431d2040de9a1ac8bff6b2a712fa1e and plan
ac751120efeba98c968ee3665c0944707bb0196a. See engine/spatial/GpuNeighborGrid.h,
NeighborDistance.h, engine/fluid/Liqua.h, tests/simd/neighbor_simd_tests.cpp,
CMakeLists.txt, tools/simd/run_parity.sh, docs/simd.md and docs/liqua.md.

The initial standalone reference compile lacked the spatial header search
directory. The corrected A/B uses the F27 headers and compares hashes per run.
Initial CMake build needed regeneration to see the new test target.
Standalone parity passed on arm64 NEON, translated x86 SSE2 and wasm128 via
Node. AVX2 unavailable here. F27, scalar and automatic selection produced
2745176553785128818 (Fixed) and 8032511086948165258 (FloatReal).
No ordinary new/new[] calls in any measured closed-tank step after warmup.
Open sparse maps and resizing can still allocate.

Apple M3 Ultra, -O2, 1,000 particles, ten warmup steps then 120 measured.
docs/evidence/liqua-pbf-f28.json records the repeat with thread CPU time.
Values in ms are medians across five runs of median, p95 and max.
The extra CPU column measures time on the thread during the worst wall step.
The difference includes scheduling delays. Wall spikes remain possible.

```text
5-run CPU medians old Fixed [3.069, 3.522, 3.897, 3.897]
5-run medians old Fixed [3.074, 3.608, 4.077]
5-run CPU medians old FloatReal [1.203, 1.403, 1.471, 1.463]
5-run medians old FloatReal [1.206, 1.403, 1.481]
5-run CPU medians scalar Fixed [3.005, 3.405, 4.286, 4.286]
5-run medians scalar Fixed [3.014, 3.413, 5.039]
5-run CPU medians scalar FloatReal [1.169, 1.344, 1.436, 1.436]
5-run medians scalar FloatReal [1.174, 1.347, 1.453]
5-run CPU medians auto Fixed [2.9, 3.209, 3.321, 3.321]
5-run medians auto Fixed [2.905, 3.21, 3.59]
5-run CPU medians auto FloatReal [1.04, 1.182, 1.23, 1.227]
5-run medians auto FloatReal [1.041, 1.19, 1.325]
```

Next verify depth, occlusion and refraction using the resident mesh. Recheck
SPATIUM and LIQUA on Metal after the build cache refresh.
