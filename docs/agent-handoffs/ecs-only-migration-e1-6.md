# ecs-only-migration — stage E1.6 handoff (match-mode state per side is a component)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1.5 landed in main as d3d29e6a). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), findings 2.3 / 2.4.

## What changed

- `engine/game/ModesData.h`: `SideMatch{zone, ruleOn[rule], level/decayTimer/lastStock/lastGain[levels entry],
  stats[MatchStat], abilityUses[player ability], outcome}`; the nine per-slot lists left `ModesState`.
- `engine/game/Modes.cpp`: setup assigns `SideMatch` on all sides; zones, timed rules, resource levels, match stats,
  outcomes read `sideOf<SideMatch>(w, slot)`; `hashModes` and `ioModesState` keep the former slot layouts
  ([slot], [rule * slots + slot], [levels entry][slot], [slot][stat]) and validate sizes on load.
- `Hypnosis.cpp` (point counters gate), `ScriptApi.cpp` (Lua modes levels / outcome), tests_modes.
- `Save.cpp kSidePoolList` + SideMatch; `kSideComponentCount` = 18.

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed.
- Full CTest: 989/994, same environment failures as E1.5 (net IPv6, compute_twin_catalog, three GPU-less tests).
- Also removed two unused `st` locals in tests/tests_raid.inc (Mac warning after E1.4).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1.7: `Strategic::treasury_` (class member holding world state) and `DirectControl` pilots → side components.
