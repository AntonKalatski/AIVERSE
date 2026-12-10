# build-memory-2 — handoff (2026-12-05)

Owner: build-testing. Branch: `feature/build-memory-2-dec05`. Follows `build-memory-initial.md` (stage 1 in main).
Goal: lower per-unit compiler memory at the source (no `-j` limits), no behaviour change.

## Commits
- `5b87207c9c` stage 1: `apps/client/GameClient.cpp` split by responsibility. `GameClient.cpp` keeps members,
  init / shutdown, frame and render services (needs every member header); `GameClientInput.cpp` (events,
  picking, selection, commands, notices), `GameClientMatch.cpp` (match files, startMatch, fitCamera, MARKUP
  repro), `GameClientLivePatch.cpp` (Debug LivePatch / MARKUP hooks) include only what they use. Bodies moved
  unchanged; one private forwarder `fxConfigureEntityEffects` so Match does not need `ClientFx.h`.
- `42e498fb71` stage 2: `aiverse_tests` in eight ordered units (`tests/tests.cpp` runner + core, `tests_content`,
  `tests_view`, `tests_model_formats`, `tests_world`, `tests_script_commands`, `tests_editor`,
  `tests_gameplay_kits`), contiguous ranges of the former file. Harness `tests/UnitTests.h`: `TEST` registers
  into the list of its part (`AIVERSE_TEST_PART`), `main()` runs part 0..7, so the run order equals the former
  source order (853 TEST names compared statically, including `#ifdef` cases). Shared helpers moved verbatim
  to `tests/UnitTests<Topic>.h` (`static` -> `static inline`, named-namespace definitions `inline`);
  `tests_mech.inc`, `tests_modes.inc`, `tests_raid.inc` include theirs. Rules documented in
  `docs/agents/contracts/build-testing.md` (Build memory, "Big units").
- `6250b27ff9` merge of origin/main `7552d6d547` (no conflicts; no split source changed in main).

## Measured (container, Linux clang 18 `-fsyntax-only`, Debug; front end only)
- GameClient.cpp 2.24 GiB / 54 s before. After: GameClient.cpp 2.20, Input 1.12, Match 1.55, LivePatch 1.49
  (0.60 with NDEBUG). The core unit stays ~2.2 GiB: `GameClientMembers.h` alone is 1.96 GiB.
- tests.cpp 2.04 GiB / 46 s before (its headers alone 1.58 GiB). After: tests 1.10, content 0.52, view 1.23,
  model_formats 0.58, world 1.10, script_commands 1.14, editor 1.40, gameplay_kits 1.09 GiB. Front-end CPU of
  the suite rises (headers parsed per part: ~160 s vs 46 s syntax-only); peak per unit and the target's wall
  time drop. Mac numbers (codegen included) pending: Mac job 95.
- Checked: every new / changed unit in Debug, `-DNDEBUG`, client `-DAIVERSE_CLIENT_NO_FX`, tests without
  editor core / modelconv / with `AIVERSE_NO_FBX`; re-checked after the main merge. `check_layers`,
  `check_registry`, `catalog.py check`, `check_contracts`, `skills/audit.py` pass. No Mac build or test run yet.

## Mac job 95 (`95-build-memory-2-gate`)
Base Debug build with the per-unit logger, base `aiverse_tests` case list, branch incremental rebuild, full
`./run-tests.sh --quick`, case order / result diff, before/after unit table.

## Next
- StudioHost.cpp: 3.48 GiB Linux syntax-only (heaviest unit). StudioHost.h includes StudioScene.h (2.01 GiB) and
  StudioGameSurface.h (1.13); hold them through Indirect / forward declarations, then split the 6.9k-line unit
  (methods are already out of line, the GameClient approach applies). tools/studio/test_*.py read
  StudioHost.cpp / StudioScene.cpp text and must read the split files.
- Re-rank with job 95's table; Renderer3D.h (195 includers).
